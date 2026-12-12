#pragma once

#include <algorithm>
#include <cstdio>
#include <string>

extern "C"
{
#include "fbink.h"
}

#include "font_manager.h"
#include "font_size_config.h"
#include "google_translate.h"
#include "languages.h"
#include "popup_view.h"
#include "touch_input.h"
#include <iostream>

using namespace std;

namespace translate_plugin
{

    class PopupApplication
    {
    public:
        PopupApplication(int argc, char *argv[])
            : source_language_(argc > 1 && argv[1] && argv[1][0] != '\0'
                                   ? argv[1]
                                   : "auto"),
              target_language_(argc > 2 && argv[2] && argv[2][0] != '\0'
                                   ? argv[2]
                                   : "vi"),
              message_(argc > 3 && argv[3] && argv[3][0] != '\0'
                           ? argv[3]
                           : "Hello World") {}

        int run()
        {
            if (!is_supported_language(source_language_, true))
            {
                std::fprintf(stderr, "Unsupported source language: %s\n",
                             source_language_.c_str());
                return 2;
            }
            if (!is_supported_language(target_language_, false, font_file_name_))
            {
                std::fprintf(stderr, "Unsupported target language: %s\n",
                             target_language_.c_str());
                return 2;
            }

            std::string translation_error;
            GoogleTranslateClient translator;

            FBInkConfig config{};
            config.wfm_mode = WFM_GL16;
            config.is_flashing = false;
            config.is_quiet = true;
            config.no_refresh = true;
            config.fontname = UNIFONTDW; // UNIFONT;
            config.fontmult = 0;

            const int framebuffer = fbink_open();
            if (framebuffer < 0)
            {
                std::fprintf(stderr, "Could not open framebuffer\n");

                return 1;
            }
            if (fbink_init(framebuffer, &config) < 0)
            {
                fbink_close(framebuffer);
                std::fprintf(stderr, "Could not initialize FBInk\n");
                return 1;
            }

            FBInkState state{};
            fbink_get_state(&config, &state);
            if (state.screen_width == 0 || state.screen_height == 0)
            {
                std::fprintf(stderr, "FBInk returned invalid screen dimensions\n");
                fbink_close(framebuffer);
                return 1;
            }
            config.fontmult = state.fontsize_mult;

            FBInkOTConfig ot_config{};

            FontManager font_manager(state.screen_dpi);
            font_manager.load(ot_config, font_file_name_);
            const int font_size_step = font_manager.uses_open_type()
                                           ? FontSizeConfig::kOpenTypeStepPx
                                           : std::max(1, static_cast<int>(state.glyph_height));

            FontSizeConfig font_size_config(FontSizeConfig::initial_popup_size_px(
                FontSizeConfig::reader_size_px(font_manager.size_px()),
                font_size_step));

            TouchInput touch;
            if (!touch.open_device(state))
            {
                std::fprintf(stderr,
                             "Could not acquire touchscreen or monitor sleep controls; popup cannot remain modal\n");
                if (font_manager.uses_open_type())
                    fbink_free_ot_fonts_v2(&ot_config);
                fbink_close(framebuffer);
                return 1;
            }

            PopupView popup(framebuffer, config, state, font_manager,
                            font_size_config, ot_config, message_);

            bool success = popup.initialize();
            if (success)
            {

                std::string translation;
                if (!popup.set_message("Translating..."))
                {
                    success = false;
                }
                else if (!translator.translate(message_, source_language_,
                                               target_language_, translation,
                                               translation_error))
                {
                    std::fprintf(stderr, "Initial translation failed: %s\n",
                                 translation_error.c_str());
                    success = popup.set_message(fallback_message());
                }
                else
                {
                    success = popup.set_message(translation);
                }
            }
            if (success)
            {
                bool close_requested = false;
                while (!close_requested)
                {
                    Gesture gesture;
                    const InputResult input_result = touch.next_gesture(gesture);
                    if (input_result == InputResult::Error)
                    {
                        std::fprintf(stderr, "Touch/power input monitoring stopped unexpectedly\n");
                        success = false;
                        break;
                    }
                    if (input_result == InputResult::SleepRequested)
                    {
                        close_requested = true;
                        break;
                    }
                    if (!popup.handle(gesture, close_requested))
                    {
                        success = false;
                        break;
                    }
                }
            }
            if (!popup.dismiss())
                success = false;

            if (font_manager.uses_open_type() &&
                fbink_free_ot_fonts_v2(&ot_config) < 0)
            {
                std::fprintf(stderr, "Failed to release loaded OpenType font\n");
                success = false;
            }
            fbink_close(framebuffer);
            return success ? 0 : 1;
        }

    private:
        static bool is_supported_language(const std::string &code, bool source)
        {
            for (const Language &language : supported_languages())
            {
                if (code == language.code && (source || code != "auto"))
                    return true;
            }
            return false;
        }

        static bool is_supported_language(const std::string &code, bool source, string &font_file_name)
        {
            for (const Language &language : supported_languages())
            {
                if (code == language.code && (source || code != "auto"))
                {
                    font_file_name = language.font_file_name;
                    return true;
                }
            }
            return false;
        }

        std::string fallback_message() const
        {
            return message_ + "\n\nTranslation failed; showing original text.";
        }

        std::string source_language_;
        std::string target_language_;
        std::string message_;
        std::string font_file_name_ = "NotoSans-Regular.ttf";
    };

} // namespace translate_plugin
