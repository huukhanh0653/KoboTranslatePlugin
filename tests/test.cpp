#include "popup.hpp"
#include "settings.hpp"
#include "translation.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sqlite3.h>
#include <stdexcept>
#include <unistd.h>

namespace {

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        const auto pattern = (std::filesystem::temp_directory_path() / "kobo-translate-test.XXXXXX").string();
        std::vector<char> name(pattern.begin(), pattern.end());
        name.push_back('\0');
        const char* directory = mkdtemp(name.data());
        if (!directory) throw std::runtime_error("Cannot create a test directory");
        path = directory;
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::filesystem::path path;
};

void checkTranslation() {
    const auto translated = GoogleTranslator::decodeResponse(R"json({
        "data": {"translations": [{
            "translatedText": "Ti\u1ebfng Vi\u1ec7t \ud83d\udcd6\nD\u00f2ng th\u1ee9 hai.",
            "detectedSourceLanguage": "en"
        }]}
    })json");
    assert(translated.text == u8"Tiếng Việt 📖\nDòng thứ hai.");
    assert(translated.sourceLanguage == "en");
    bool rejected = false;
    try {
        GoogleTranslator::decodeResponse(R"({"data":{"translations":[]}})");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    assert(rejected);

    const auto errorMessage = [](long status, std::string_view response) -> std::string {
        try {
            GoogleTranslator::decodeResponse(response, status);
        } catch (const std::runtime_error& error) {
            return error.what();
        }
        throw std::runtime_error("An HTTP error was parsed as a translation");
    };
    assert(errorMessage(403, R"({"error":{"errors":[{"reason":"dailyLimitExceeded"}]}})") ==
           "Daily Google Translate quota reached. It resets at midnight Pacific Time.");
    assert(errorMessage(403, R"({"error":{"message":"Daily Limit Exceeded"}})") ==
           "Daily Google Translate quota reached. It resets at midnight Pacific Time.");
    assert(errorMessage(403, R"({"error":{"message":"User Rate Limit Exceeded"}})") ==
           "Google Translate rate limit reached. Try again in a minute.");
    assert(errorMessage(403, R"({"error":{"errors":[{"reason":"quotaExceeded"}]}})") ==
           "Google Translate quota exceeded.");
    assert(errorMessage(403, R"({"error":{"status":"PERMISSION_DENIED"}})") ==
           "Google rejected the API key or project access.");
    assert(errorMessage(429, "") == "Google Translate quota exceeded.");
}

void checkReaderSettings(Settings::Reader settings) {
    const TemporaryDirectory temporary;
    settings.preferencesFile = (temporary.path / "nickel.conf").string();
    settings.databaseFile = (temporary.path / "reader.sqlite").string();
    std::ofstream(settings.preferencesFile)
        << "[Other]\nreadingFontSize=15\n[Reading]\n"
           "readingFontFamily=\"Default Family\"\nreadingFontSize=31\nDarkMode=true\n";

    auto style = NickelPreferences(settings).read();
    assert(style.family == "Default Family" && style.fontSize == 31 && style.darkMode);
    assert(!std::filesystem::exists(settings.databaseFile));

    sqlite3* database = nullptr;
    if (sqlite3_open(settings.databaseFile.c_str(), &database) != SQLITE_OK) {
        throw std::runtime_error("Cannot create test database");
    }
    const int status = sqlite3_exec(database, R"sql(
        CREATE TABLE content (ContentID TEXT, BookID TEXT, ContentType INTEGER, DateLastRead TEXT);
        CREATE TABLE content_settings (ContentID TEXT, ContentType INTEGER, DateModified TEXT,
                                       ReadingFontFamily TEXT, ReadingFontSize INTEGER);
        INSERT INTO content VALUES ('old', NULL, 6, '2026-10-10'), ('new', NULL, 6, '2026-12-09'),
                                   ('chapter', 'new', 9, '2026-12-10');
        INSERT INTO content_settings VALUES ('old', 6, '2026-10-10', 'Other', 50),
                                            ('new', 6, '2026-12-09', 'Book Family', 42);
    )sql", nullptr, nullptr, nullptr);
    sqlite3_close(database);
    if (status != SQLITE_OK) throw std::runtime_error("Cannot prepare test database");
    style = NickelPreferences(settings).read();
    assert(style.family == "Book Family" && style.fontSize == 42 && style.darkMode);
}

void checkPopup(Settings settings, const char* fontPath) {
    settings.reader.fallbackFontFile = fontPath;
    ReaderFont font(settings.reader, {"", 34, false}, 300, settings.popup.referenceDpi);
    const auto wrapped = font.wrap(u8"ậ ệ ắ ộ", font.textWidth(U"ậ ệ"));
    assert(wrapped.size() == 2 && wrapped[0] == U"ậ ệ" && wrapped[1] == U"ắ ộ");
    const auto blankLines = font.wrap("abc\n\ndef\n", 500);
    assert(blankLines.size() == 4 && blankLines[1].empty() && blankLines[3].empty());

    constexpr int width = 1264, height = 1680;
    TranslationPopup popup(settings.popup, font, width, height, 300, false);
    popup.setContent("Good morning", "en", u8"Chào buổi sáng", "vi");
    const auto shortBounds = popup.bounds();
    assert(shortBounds.x == (width - shortBounds.width) / 2);
    assert(shortBounds.y == (height - shortBounds.height) / 2);
    assert(!popup.scrollable());
    const auto shortImage = popup.render();
    assert(shortImage.pixels().size() == static_cast<size_t>(shortBounds.width) * shortBounds.height);
    assert(popup.handle({{10, 10}, {10, 10}}) == TranslationPopup::Action::None);
    const Point close{shortBounds.x + shortBounds.width - 2 * settings.popup.padding,
                      shortBounds.y + settings.popup.padding + 5};
    assert(popup.handle({close, close}) == TranslationPopup::Action::Close);
    assert(popup.handle({{10, 10}, close}) == TranslationPopup::Action::None);

    std::string longText;
    for (int line = 0; line < 110; ++line) {
        longText += std::to_string(line) + u8" Đoạn văn dài có dấu tiếng Việt.\n";
    }
    popup.setContent(longText, "vi", longText, "vi");
    const auto longBounds = popup.bounds();
    assert(popup.scrollable() && longBounds.height > shortBounds.height);
    assert(longBounds.height <= height * settings.popup.maximumHeightPercent / 100);
    const Point first{longBounds.x + longBounds.width / 2, longBounds.y + 300};
    const Point last{first.x, first.y - 120};
    const auto before = popup.render();
    assert(popup.handle({first, last}) == TranslationPopup::Action::Redraw);
    const auto after = popup.render();
    assert(before.pixels() != after.pixels());
    assert(popup.handle({last, first}) == TranslationPopup::Action::Redraw);
    assert(before.pixels() == popup.render().pixels());

    const Point trackBottom{longBounds.x + longBounds.width - settings.popup.padding - 5,
                            longBounds.y + longBounds.height - settings.popup.padding - 5};
    assert(popup.handle({trackBottom, trackBottom}) == TranslationPopup::Action::Redraw);
    while (popup.handle({first, last}) == TranslationPopup::Action::Redraw) {}
    assert(popup.render().pixels() != before.pixels());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: tests CONFIG FONT\n";
        return 2;
    }
    const auto settings = Settings::load(argv[1]);
    checkTranslation();
    checkReaderSettings(settings.reader);
    checkPopup(settings, argv[2]);
    std::cout << "Google JSON, Nickel font settings, UTF-8 layout and popup gestures passed\n";
}
