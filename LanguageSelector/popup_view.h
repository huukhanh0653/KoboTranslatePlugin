#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
#include "fbink.h"
}

#include "font_manager.h"
#include "font_size_config.h"
#include "geometry.h"
#include "languages.h"
#include "screen_snapshot.h"
#include "text_layout.h"
#include "touch_input.h"

namespace translate_plugin {

enum class SelectorAction {
    None,
    Translate,
    Close
};

class PopupView {
public:
    PopupView(int framebuffer, FBInkConfig& config, FBInkState state,
              FontManager& font_manager, FontSizeConfig& font_size_config,
              FBInkOTConfig& ot_config, const std::string& message)
        : framebuffer_(framebuffer), config_(config), state_(state),
          font_manager_(font_manager), font_size_config_(font_size_config),
          ot_config_(ot_config), message_(message),
          source_code_("auto"), target_code_("vi") {
        for (const Language& language : supported_languages()) {
            languages_.push_back(&language);
        }
        std::stable_sort(languages_.begin(), languages_.end(),
            [](const Language* left, const Language* right) {
                const bool left_is_auto = std::string(left->code) == "auto";
                const bool right_is_auto = std::string(right->code) == "auto";
                if (left_is_auto != right_is_auto) return left_is_auto;
                return lower(left->name) < lower(right->name);
            });
        update_filtered_languages();
    }

    bool initialize() {
        font_size_px_ = font_size_config_.size_px();
        if (font_manager_.uses_open_type()) {
            cell_width_ = font_size_config_.estimated_glyph_width_px();
            line_height_ = font_size_config_.line_height_px();
        } else {
            config_.fontmult = font_size_config_.fbink_font_multiplier(
                state_.glyph_height);
            if (fbink_init(framebuffer_, &config_) < 0) {
                std::fprintf(stderr, "FBInk could not apply the selector font size\n");
                return false;
            }
            fbink_get_state(&config_, &state_);
            config_.fontmult = state_.fontsize_mult;
            cell_width_ = std::max(1, state_.glyph_width * config_.fontmult);
            line_height_ = std::max(
                1, state_.glyph_height * config_.fontmult + 6);
        }

        layout_ = PopupLayout::create(state_.screen_width,
                                      state_.screen_height, line_height_);
        if (!snapshot_.capture(framebuffer_, layout_.popup)) return false;
        return draw();
    }

    bool dismiss() {
        return snapshot_.restore_and_refresh(framebuffer_, config_);
    }

    bool handle(const Gesture& gesture, SelectorAction& action) {
        action = SelectorAction::None;
        if (!gesture.moved &&
            !layout_.popup.contains(gesture.end_x, gesture.end_y)) {
            action = SelectorAction::Close;
            return true;
        }
        if (mode_ == Mode::Main) return handle_main(gesture, action);
        return handle_picker(gesture);
    }

    const std::string& source_code() const { return source_code_; }
    const std::string& target_code() const { return target_code_; }

private:
    enum class Mode {
        Main,
        SourcePicker,
        TargetPicker
    };

    static std::string lower(const std::string& value) {
        std::string result = value;
        std::transform(result.begin(), result.end(), result.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        return result;
    }

    static bool contains_case_insensitive(const std::string& value,
                                          const std::string& query) {
        return lower(value).find(query) != std::string::npos;
    }

    bool handle_main(const Gesture& gesture, SelectorAction& action) {
        if (gesture.moved) return true;
        if (layout_.close_button.contains(gesture.end_x, gesture.end_y)) {
            action = SelectorAction::Close;
            return true;
        }
        if (layout_.source_selector.contains(gesture.end_x, gesture.end_y)) {
            open_picker(Mode::SourcePicker);
            return draw();
        }
        if (layout_.target_selector.contains(gesture.end_x, gesture.end_y)) {
            open_picker(Mode::TargetPicker);
            return draw();
        }
        if (layout_.translate_button.contains(gesture.end_x, gesture.end_y)) {
            action = SelectorAction::Translate;
        }
        return true;
    }

    bool handle_picker(const Gesture& gesture) {
        if (layout_.close_button.contains(gesture.end_x, gesture.end_y) &&
            !gesture.moved) {
            mode_ = Mode::Main;
            return draw();
        }

        if (gesture.moved) {
            if (layout_.result_area.contains(gesture.start_x, gesture.start_y) ||
                layout_.scrollbar.contains(gesture.start_x, gesture.start_y)) {
                const int rows = std::max(
                    1, std::abs(gesture.delta_y) / layout_.result_row_height);
                const int direction = gesture.delta_y < 0 ? 1 : -1;
                const int next = std::max(
                    0, std::min(max_list_offset_, list_offset_ + direction * rows));
                if (next == list_offset_) return true;
                list_offset_ = next;
                return draw();
            }
            return true;
        }

        if (layout_.scrollbar.contains(gesture.end_x, gesture.end_y)) {
            const int position = std::max(0, std::min(
                layout_.scrollbar.height - 1,
                gesture.end_y - layout_.scrollbar.y));
            const int next = position * max_list_offset_ /
                             std::max(1, layout_.scrollbar.height - 1);
            if (next == list_offset_) return true;
            list_offset_ = next;
            return draw();
        }

        if (layout_.result_area.contains(gesture.end_x, gesture.end_y)) {
            const int row = (gesture.end_y - layout_.result_area.y) /
                            layout_.result_row_height;
            const size_t index = static_cast<size_t>(list_offset_ + row);
            if (index < filtered_languages_.size()) {
                const Language* selected = filtered_languages_[index];
                if (mode_ == Mode::SourcePicker) source_code_ = selected->code;
                else target_code_ = selected->code;
                mode_ = Mode::Main;
                query_.clear();
                update_filtered_languages();
                return draw();
            }
        }

        for (const KeyboardKey& key : keyboard_keys(layout_)) {
            if (key.bounds.contains(gesture.end_x, gesture.end_y)) {
                return apply_key(key);
            }
        }
        return true;
    }

    void open_picker(Mode mode) {
        mode_ = mode;
        query_.clear();
        list_offset_ = 0;
        update_filtered_languages();
    }

    void update_filtered_languages() {
        filtered_languages_.clear();
        for (const Language* language : languages_) {
            if (mode_ == Mode::TargetPicker &&
                std::string(language->code) == "auto") {
                continue;
            }
            if (query_.empty() ||
                contains_case_insensitive(language->name, query_) ||
                contains_case_insensitive(language->code, query_)) {
                filtered_languages_.push_back(language);
            }
        }
        max_list_offset_ = std::max(
            0, static_cast<int>(filtered_languages_.size()) -
               layout_.visible_results);
        list_offset_ = std::min(list_offset_, max_list_offset_);
    }

    bool apply_key(const KeyboardKey& key) {
        switch (key.action) {
            case KeyboardKey::Action::Character:
                if (query_.size() < 48) query_ += key.value;
                break;
            case KeyboardKey::Action::Space:
                if (query_.size() < 48 &&
                    (query_.empty() || query_.back() != ' ')) {
                    query_ += ' ';
                }
                break;
            case KeyboardKey::Action::Backspace:
                if (!query_.empty()) query_.pop_back();
                break;
            case KeyboardKey::Action::Clear:
                query_.clear();
                break;
            case KeyboardKey::Action::Back:
                mode_ = Mode::Main;
                query_.clear();
                return draw();
        }
        list_offset_ = 0;
        update_filtered_languages();
        return draw();
    }

    const Language& language_for(const std::string& code) const {
        for (const Language* language : languages_) {
            if (code == language->code) return *language;
        }
        return supported_languages().front();
    }

    bool draw() {
        if (!clear_rect(layout_.popup, false) ||
            !border(layout_.popup, 3)) {
            std::fprintf(stderr, "Failed to draw language selector frame\n");
            return false;
        }

        const bool drawn = mode_ == Mode::Main ? draw_main() : draw_picker();
        if (!drawn) return false;
        if (fbink_refresh(framebuffer_,
                          static_cast<unsigned short>(layout_.popup.y),
                          static_cast<unsigned short>(layout_.popup.x),
                          static_cast<unsigned short>(layout_.popup.width),
                          static_cast<unsigned short>(layout_.popup.height),
                          &config_) < 0) {
            std::fprintf(stderr, "Failed to refresh language selector\n");
            return false;
        }
        return true;
    }

    bool draw_main() {
        const int title_y = layout_.popup.y + layout_.padding;
        if (!draw_text("Chọn ngôn ngữ", layout_.popup.x + layout_.padding,
                       title_y, layout_.close_button.x -
                       layout_.popup.x - layout_.padding,
                       layout_.close_button.height, false) ||
            !draw_box(layout_.close_button) ||
            !draw_text("X", layout_.close_button.x, layout_.close_button.y,
                       layout_.close_button.width,
                       layout_.close_button.height, true)) {
            return false;
        }

        const int label_x = layout_.popup.x + layout_.padding;
        const int label_width = layout_.source_selector.x - label_x - 8;
        if (!draw_text("Nguồn", label_x, layout_.source_selector.y,
                       label_width, layout_.source_selector.height, false) ||
            !draw_box(layout_.source_selector) ||
            !draw_text(language_label(language_for(source_code_)),
                       layout_.source_selector.x + 8,
                       layout_.source_selector.y,
                       layout_.source_selector.width - 16,
                       layout_.source_selector.height, false) ||
            !draw_text("Đích", label_x, layout_.target_selector.y,
                       label_width, layout_.target_selector.height, false) ||
            !draw_box(layout_.target_selector) ||
            !draw_text(language_label(language_for(target_code_)),
                       layout_.target_selector.x + 8,
                       layout_.target_selector.y,
                       layout_.target_selector.width - 16,
                       layout_.target_selector.height, false)) {
            return false;
        }

        const int preview_y = layout_.target_selector.y +
                             layout_.target_selector.height + layout_.padding;
        const std::string preview = "Đã nhận văn bản: " +
            std::to_string(decode_utf8(message_).size()) + " ký tự";
        if (!draw_text(preview, label_x, preview_y,
                       layout_.popup.width - layout_.padding * 2,
                       layout_.line_height, false) ||
            !draw_box(layout_.translate_button) ||
            !draw_text("Dịch", layout_.translate_button.x,
                       layout_.translate_button.y,
                       layout_.translate_button.width,
                       layout_.translate_button.height, true)) {
            return false;
        }
        return true;
    }

    bool draw_picker() {
        const char* title = mode_ == Mode::SourcePicker
            ? "Chọn ngôn ngữ nguồn" : "Chọn ngôn ngữ đích";
        const int title_y = layout_.popup.y + layout_.padding;
        if (!draw_text(title, layout_.popup.x + layout_.padding,
                       title_y, layout_.close_button.x -
                       layout_.popup.x - layout_.padding,
                       layout_.close_button.height, false) ||
            !draw_box(layout_.close_button) ||
            !draw_text("X", layout_.close_button.x, layout_.close_button.y,
                       layout_.close_button.width,
                       layout_.close_button.height, true) ||
            !draw_box(layout_.search_field)) {
            return false;
        }

        const std::string search_text = query_.empty()
            ? "Tìm ngôn ngữ..." : query_;
        if (!draw_text(search_text,
                       layout_.search_field.x + 8,
                       layout_.search_field.y,
                       layout_.search_field.width - 16,
                       layout_.search_field.height, false) ||
            !draw_box(layout_.result_area)) {
            return false;
        }

        if (filtered_languages_.empty() &&
            !draw_text("Không tìm thấy ngôn ngữ",
                       layout_.result_area.x, layout_.result_area.y,
                       layout_.result_area.width,
                       layout_.result_area.height, true)) {
            return false;
        }

        for (int row = 0; row < layout_.visible_results; ++row) {
            const size_t index = static_cast<size_t>(list_offset_ + row);
            if (index >= filtered_languages_.size()) break;
            const int y = layout_.result_area.y +
                          row * layout_.result_row_height;
            const Rect item {
                layout_.result_area.x + 2,
                y + 1,
                layout_.result_area.width - 4,
                layout_.result_row_height - 2
            };
            const Language& language = *filtered_languages_[index];
            if (!draw_text(language.name, item.x + 8, item.y,
                           item.width - 100, item.height, false) ||
                !draw_text(language.code, item.x + item.width - 96,
                           item.y, 88, item.height, false)) {
                return false;
            }
        }

        if (!draw_picker_scrollbar()) return false;
        for (const KeyboardKey& key : keyboard_keys(layout_)) {
            if (!draw_box(key.bounds) ||
                !draw_text(key.label, key.bounds.x, key.bounds.y,
                           key.bounds.width, key.bounds.height, true)) {
                return false;
            }
        }
        return true;
    }

    static std::string language_label(const Language& language) {
        return std::string(language.name) + " (" + language.code + ")";
    }

    bool draw_picker_scrollbar() {
        if (max_list_offset_ <= 0) return true;
        if (!clear_rect(layout_.scrollbar, false)) return false;
        const int thumb_height = std::max(
            24, layout_.scrollbar.height * layout_.visible_results /
                static_cast<int>(filtered_languages_.size()));
        const int travel = layout_.scrollbar.height - thumb_height;
        const int thumb_y = layout_.scrollbar.y +
            travel * list_offset_ / std::max(1, max_list_offset_);
        return clear_rect({layout_.scrollbar.x + 3, thumb_y,
                           layout_.scrollbar.width - 6, thumb_height}, true);
    }

    bool draw_text(const std::string& text, int x, int y, int width,
                   int height, bool centered) {
        if (font_manager_.uses_open_type()) {
            FBInkOTConfig text_config = ot_config_;
            text_config.margins.top = static_cast<short>(y);
            text_config.margins.bottom = static_cast<short>(
                static_cast<int>(state_.screen_height) - y - height);
            text_config.margins.left = static_cast<short>(x);
            text_config.margins.right = static_cast<short>(
                static_cast<int>(state_.screen_width) - x - width);
            text_config.size_px = static_cast<unsigned short>(font_size_px_);
            text_config.is_centered = centered;
            FBInkConfig draw_config = config_;
            draw_config.is_centered = centered;
            return fbink_print_ot(framebuffer_, text.c_str(), &text_config,
                                  &draw_config, nullptr) >= 0;
        }

        FBInkConfig draw_config = config_;
        draw_config.halign = NONE;
        draw_config.valign = NONE;
        draw_config.is_centered = false;
        int text_x = x;
        if (centered) {
            const int text_width = text_columns(text) * cell_width_;
            text_x += std::max(0, (width - text_width) / 2);
        }
        draw_config.col = static_cast<short>(text_x / cell_width_);
        draw_config.hoffset = static_cast<short>(text_x % cell_width_);
        draw_config.row = static_cast<short>(y /
            std::max(1, static_cast<int>(state_.glyph_height) *
                        config_.fontmult));
        return fbink_print(framebuffer_, text.c_str(), &draw_config) >= 0;
    }

    bool clear_rect(const Rect& rect, bool inverted) {
        FBInkConfig draw_config = config_;
        draw_config.is_inverted = inverted;
        FBInkRect area {
            static_cast<unsigned short>(rect.x),
            static_cast<unsigned short>(rect.y),
            static_cast<unsigned short>(rect.width),
            static_cast<unsigned short>(rect.height)
        };
        if (fbink_cls(framebuffer_, &draw_config, &area, false) < 0) {
            std::fprintf(stderr, "Failed to clear language selector area\n");
            return false;
        }
        return true;
    }

    bool border(const Rect& rect, int thickness) {
        if (rect.width < thickness * 2 || rect.height < thickness * 2) {
            return true;
        }
        return clear_rect({rect.x, rect.y, rect.width, thickness}, true) &&
               clear_rect({rect.x, rect.y + rect.height - thickness,
                           rect.width, thickness}, true) &&
               clear_rect({rect.x, rect.y, thickness, rect.height}, true) &&
               clear_rect({rect.x + rect.width - thickness, rect.y,
                           thickness, rect.height}, true);
    }

    bool draw_box(const Rect& rect) {
        return clear_rect(rect, false) && border(rect, 2);
    }

    int framebuffer_;
    FBInkConfig& config_;
    FBInkState state_;
    FontManager& font_manager_;
    FontSizeConfig& font_size_config_;
    FBInkOTConfig& ot_config_;
    std::string message_;
    std::string source_code_;
    std::string target_code_;
    std::string query_;
    std::vector<const Language*> languages_;
    std::vector<const Language*> filtered_languages_;
    PopupLayout layout_;
    ScreenSnapshot snapshot_;
    Mode mode_ = Mode::Main;
    int font_size_px_ = 1;
    int cell_width_ = 1;
    int line_height_ = 1;
    int list_offset_ = 0;
    int max_list_offset_ = 0;
};

} // namespace translate_plugin
