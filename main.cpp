#include "device.hpp"
#include "settings.hpp"
#include "translation.hpp"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <future>
#include <stdexcept>
#include <string_view>
#include <sys/file.h>
#include <unistd.h>

namespace {

constexpr char lockPath[] = "/tmp/kobo-translate.lock";
constexpr int pollIntervalMilliseconds = 150;
volatile std::sig_atomic_t interrupted = 0;

void handleSignal(int) { interrupted = 1; }

class PopupLock {
public:
    PopupLock() : descriptor_(open(lockPath, O_CREAT | O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0600)) {
        if (descriptor_ < 0) throw std::runtime_error("Cannot open the popup lock file");
        if (flock(descriptor_, LOCK_EX | LOCK_NB) != 0) {
            close(descriptor_);
            descriptor_ = -1;
        }
    }
    ~PopupLock() { if (descriptor_ >= 0) close(descriptor_); }
    bool acquired() const { return descriptor_ >= 0; }

private:
    int descriptor_;
};

class PendingTranslation {
public:
    ~PendingTranslation() { cancelled_ = true; }

    void start(const Settings::Google& settings, const std::string& selection) {
        future_ = std::async(std::launch::async, [this, &settings, &selection] {
            return GoogleTranslator(settings).translate(selection, cancelled_);
        });
    }

    bool ready() const {
        return future_.valid() && future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }

    Translation finish() { return future_.get(); }

private:
    std::atomic_bool cancelled_{false};
    std::future<Translation> future_;
};

void runPopup(const Settings& settings, const std::string& selection) {
    const PopupLock lock;
    if (!lock.acquired()) return;

    const auto readerStyle = NickelPreferences(settings.reader).read();
    std::string sourceLanguage = settings.google.sourceLanguage == "auto" ? "" : settings.google.sourceLanguage;
    std::string result = "Translating…";
    PendingTranslation request;

    // The framebuffer restores the book before the input devices release their grabs.
    std::optional<ModalInput> input;
    Framebuffer framebuffer;
    input.emplace(settings.input, framebuffer.state());

    std::unique_ptr<ReaderFont> font;
    std::unique_ptr<TranslationPopup> popup;
    const auto rebuild = [&] {
        const auto& screen = framebuffer.state();
        const int dpi = screen.screen_dpi ? screen.screen_dpi : settings.popup.referenceDpi;
        popup.reset();
        font = std::make_unique<ReaderFont>(settings.reader, readerStyle, dpi, settings.popup.referenceDpi);
        popup = std::make_unique<TranslationPopup>(settings.popup, *font,
            static_cast<int>(screen.screen_width), static_cast<int>(screen.screen_height), dpi, readerStyle.darkMode);
        popup->setContent(selection, sourceLanguage, result, settings.google.targetLanguage);
        framebuffer.present(*popup);
    };
    rebuild();
    request.start(settings.google, selection);

    while (!interrupted) {
        const bool screenChanged = framebuffer.updateState();
        if (screenChanged) input->setScreen(framebuffer.state());

        bool resultChanged = false;
        if (request.ready()) {
            try {
                auto translation = request.finish();
                result = std::move(translation.text);
                if (!translation.sourceLanguage.empty()) sourceLanguage = std::move(translation.sourceLanguage);
            } catch (const std::exception& error) {
                result = error.what();
            }
            resultChanged = true;
        }

        if (screenChanged) {
            rebuild();
        } else if (resultChanged) {
            popup->setContent(selection, sourceLanguage, result, settings.google.targetLanguage);
            framebuffer.present(*popup);
        }

        if (auto gesture = input->waitForGesture(pollIntervalMilliseconds)) {
            const auto action = popup->handle(*gesture);
            if (action == TranslationPopup::Action::Close) break;
            if (action == TranslationPopup::Action::Redraw) framebuffer.present(*popup);
        }
    }
    framebuffer.restore();
}

}  // namespace

int main(int argc, char* argv[]) {
    constexpr char usage[] = "Usage: kobo-translate [--config FILE] -- SELECTED_TEXT\n";

    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::fputs(usage, stdout);
        return 0;
    }

    try {
        int index = 1;
        std::string configPath = defaultConfigPath;
        if (index + 1 < argc && std::string_view(argv[index]) == "--config") {
            configPath = argv[index + 1];
            index += 2;
        }
        if (index + 2 != argc || std::string_view(argv[index]) != "--") {
            std::fputs(usage, stderr);
            return 2;
        }
        const std::string selection = argv[index + 1];
        if (selection.find_first_not_of(" \t\r\n") == std::string::npos) {
            throw std::runtime_error("Select some text before opening the translator");
        }

        std::signal(SIGINT, handleSignal);
        std::signal(SIGTERM, handleSignal);
        const auto settings = Settings::load(configPath);
        runPopup(settings, selection);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Kobo Translate: %s\n", error.what());
        return 1;
    }
}
