#pragma once

#include <algorithm>
#include <cstdio>
#include <string>
#include <unistd.h>

extern "C" {
#include "fbink.h"
}

#include "font_manager.h"
#include "font_size_config.h"
#include "popup_view.h"
#include "touch_input.h"

namespace translate_plugin {

class PopupApplication {
public:
    PopupApplication(int argc, char* argv[])
        : message_(argc > 1 && argv[1] ? argv[1] : "") {}

    int run() {
        if (message_.empty()) {
            std::fprintf(stderr, "Usage: language-selector <selected-text>\n");
            return 2;
        }

        std::string source;
        std::string target;
        bool translate_requested = false;
        const int ui_result = run_selector(source, target, translate_requested);
        if (ui_result != 0 || !translate_requested) return ui_result;

        char* translator_arguments[] = {
            const_cast<char*>(kTranslatorPath),
            source.data(),
            target.data(),
            message_.data(),
            nullptr
        };
        execv(kTranslatorPath, translator_arguments);
        std::perror("Could not start google-translate");
        return 127;
    }

private:
    static constexpr const char* kTranslatorPath =
        "/mnt/onboard/.adds/translate/google-translate";

    int run_selector(std::string& source, std::string& target,
                     bool& translate_requested) {
        FBInkConfig config {};
        config.wfm_mode = WFM_GL16;
        config.is_flashing = false;
        config.is_quiet = true;
        config.no_refresh = true;
        config.fontname = UNIFONTDW;
        config.fontmult = 0;

        const int framebuffer = fbink_open();
        if (framebuffer < 0) {
            std::fprintf(stderr, "Could not open framebuffer\n");
            return 1;
        }
        if (fbink_init(framebuffer, &config) < 0) {
            fbink_close(framebuffer);
            std::fprintf(stderr, "Could not initialize FBInk\n");
            return 1;
        }

        FBInkState state {};
        fbink_get_state(&config, &state);
        if (state.screen_width == 0 || state.screen_height == 0) {
            fbink_close(framebuffer);
            std::fprintf(stderr, "FBInk returned invalid screen dimensions\n");
            return 1;
        }
        config.fontmult = state.fontsize_mult;

        FBInkOTConfig ot_config {};
        FontManager font_manager(state.screen_dpi);
        font_manager.load(ot_config, "NotoSans-Regular.ttf");
        const int font_step = font_manager.uses_open_type()
            ? FontSizeConfig::kOpenTypeStepPx
            : std::max(1, static_cast<int>(state.glyph_height));
        FontSizeConfig font_size_config(FontSizeConfig::initial_popup_size_px(
            FontSizeConfig::reader_size_px(font_manager.size_px()),
            font_step));

        TouchInput touch;
        if (!touch.open_device(state)) {
            std::fprintf(stderr,
                         "Could not acquire touchscreen or monitor sleep controls\n");
            if (font_manager.uses_open_type()) {
                fbink_free_ot_fonts_v2(&ot_config);
            }
            fbink_close(framebuffer);
            return 1;
        }

        PopupView popup(framebuffer, config, state, font_manager,
                        font_size_config, ot_config, message_);
        bool success = popup.initialize();
        bool finished = !success;
        while (success && !finished) {
            Gesture gesture;
            const InputResult input_result = touch.next_gesture(gesture);
            if (input_result == InputResult::Error) {
                std::fprintf(stderr, "Touch/power input monitoring stopped unexpectedly\n");
                success = false;
                break;
            }
            if (input_result == InputResult::SleepRequested) {
                finished = true;
                break;
            }

            SelectorAction action = SelectorAction::None;
            if (!popup.handle(gesture, action)) {
                success = false;
                break;
            }
            if (action == SelectorAction::Translate) {
                source = popup.source_code();
                target = popup.target_code();
                translate_requested = true;
                finished = true;
            } else if (action == SelectorAction::Close) {
                finished = true;
            }
        }

        if (!popup.dismiss()) success = false;
        if (font_manager.uses_open_type() &&
            fbink_free_ot_fonts_v2(&ot_config) < 0) {
            std::fprintf(stderr, "Failed to release selector OpenType font\n");
            success = false;
        }
        fbink_close(framebuffer);
        return success ? 0 : 1;
    }

    std::string message_;
};

} // namespace translate_plugin
