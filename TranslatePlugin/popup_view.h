#pragma once

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
#include "fbink.h"
}

#include "font_manager.h"
#include "font_size_config.h"
#include "geometry.h"
#include "screen_snapshot.h"
#include "text_layout.h"
#include "touch_input.h"

namespace translate_plugin {

class PopupView {
public:
    PopupView(int framebuffer, FBInkConfig& config, FBInkState state,
              FontManager& font_manager, FontSizeConfig& font_size_config,
              FBInkOTConfig& ot_config,
              const std::string& message)
        : framebuffer_(framebuffer), config_(config), state_(state),
          font_manager_(font_manager), font_size_config_(font_size_config),
          ot_config_(ot_config),
          message_(message.empty() ? " " : message) {}

    bool initialize() {
        if (!apply_font_size()) return false;

        layout_ = PopupLayout::create(state_.screen_width, state_.screen_height,
                                      cell_width_, line_height_,
                                      1,
                                      FontSizeConfig::maximum_line_height_px());
        if (!wrap_message()) return false;
        layout_ = PopupLayout::create(state_.screen_width, state_.screen_height,
                                      cell_width_, line_height_,
                                      static_cast<int>(lines_.size()),
                                      FontSizeConfig::maximum_line_height_px());
        update_scroll_limits();
        if (!snapshot_.capture(framebuffer_, layout_.popup)) return false;
        return draw();
    }

    bool dismiss() {
        return snapshot_.restore_and_refresh(framebuffer_, config_);
    }

    bool set_message(const std::string& message) {
        message_ = message.empty() ? " " : message;
        if (!wrap_message()) return false;
        scroll_offset_ = 0;
        update_scroll_limits();
        return draw();
    }

    bool handle(const Gesture& gesture, bool& close_requested) {
        if (!gesture.moved &&
            !layout_.popup.contains(gesture.end_x, gesture.end_y)) {
            close_requested = true;
            return true;
        }
        if (point_in_rect(gesture.start_x, gesture.start_y, layout_.close_button) &&
            point_in_rect(gesture.end_x, gesture.end_y, layout_.close_button, 8)) {
            close_requested = true;
            return true;
        }
        if (point_in_rect(gesture.start_x, gesture.start_y,
                          layout_.font_decrease_button) &&
            point_in_rect(gesture.end_x, gesture.end_y,
                          layout_.font_decrease_button, 8)) {
            return change_font_size(-font_size_step());
        }
        if (point_in_rect(gesture.start_x, gesture.start_y,
                          layout_.font_increase_button) &&
            point_in_rect(gesture.end_x, gesture.end_y,
                          layout_.font_increase_button, 8)) {
            return change_font_size(font_size_step());
        }
        if (!layout_.popup.contains(gesture.start_x, gesture.start_y) ||
            !layout_.popup.contains(gesture.end_x, gesture.end_y) || max_scroll_ == 0) {
            return true;
        }

        int next_scroll = scroll_offset_;
        if (layout_.scrollbar.contains(gesture.end_x, gesture.end_y)) {
            const int track_position = std::max(0, std::min(layout_.scrollbar.height - 1,
                gesture.end_y - layout_.scrollbar.y));
            next_scroll = track_position * max_scroll_ /
                std::max(1, layout_.scrollbar.height - 1);
        } else {
            const int delta = gesture.end_y - gesture.start_y;
            if (delta < -18) next_scroll += std::max(1, (-delta) / line_height_);
            else if (delta > 18) next_scroll -= std::max(1, delta / line_height_);
            else if (layout_.text_area.contains(gesture.end_x, gesture.end_y)) {
                const int midpoint = layout_.text_area.y + layout_.text_area.height / 2;
                next_scroll += gesture.end_y >= midpoint ? 1 : -1;
            }
        }
        next_scroll = std::max(0, std::min(max_scroll_, next_scroll));
        if (next_scroll == scroll_offset_) return true;
        scroll_offset_ = next_scroll;
        return draw();
    }

private:
    bool apply_font_size() {
        font_size_px_ = font_size_config_.size_px();
        if (font_manager_.uses_open_type()) {
            cell_width_ = font_size_config_.estimated_glyph_width_px();
            line_height_ = font_size_config_.line_height_px();
            return true;
        }

        const uint8_t previous_multiplier = config_.fontmult;
        config_.fontmult = font_size_config_.fbink_font_multiplier(state_.glyph_height);
        if (config_.fontmult != previous_multiplier &&
            fbink_init(framebuffer_, &config_) < 0) {
            config_.fontmult = previous_multiplier;
            std::fprintf(stderr, "FBInk could not apply the fallback font size\n");
            return false;
        }
        fbink_get_state(&config_, &state_);
        config_.fontmult = state_.fontsize_mult;
        font_size_config_.set_size_px(
            static_cast<int>(state_.glyph_height) * config_.fontmult);
        font_size_px_ = font_size_config_.size_px();
        cell_width_ = std::max(1, state_.glyph_width * config_.fontmult);
        line_height_ = std::max(1, state_.glyph_height * config_.fontmult + 6);
        return true;
    }

    int font_size_step() const {
        return font_manager_.uses_open_type()
            ? FontSizeConfig::kOpenTypeStepPx
            : std::max(1, static_cast<int>(state_.glyph_height));
    }

    bool change_font_size(int delta_px) {
        const int previous_size = font_size_config_.size_px();
        if (!font_size_config_.change_by(delta_px)) return true;
        if (!apply_font_size()) {
            font_size_config_.set_size_px(previous_size);
            return false;
        }
        if (!wrap_message()) return false;
        update_scroll_limits();
        return draw();
    }

    bool wrap_message() {
        if (!font_manager_.uses_open_type()) {
            max_columns_ = std::max(1, layout_.text_area.width / cell_width_);
            lines_ = wrap_text(message_, max_columns_);
            return true;
        }

        FBInkOTConfig measure_config = ot_config_;
        measure_config.margins.top = static_cast<short>(layout_.text_area.y);
        measure_config.margins.bottom = static_cast<short>(
            static_cast<int>(state_.screen_height) -
            layout_.text_area.y - line_height_);
        measure_config.margins.left = static_cast<short>(layout_.text_area.x);
        measure_config.margins.right = static_cast<short>(
            static_cast<int>(state_.screen_width) -
            layout_.text_area.x - layout_.text_area.width);
        measure_config.size_px = static_cast<unsigned short>(font_size_px_);
        measure_config.is_centered = false;
        measure_config.compute_only = true;

        const auto can_fit = [&](const std::string& text, bool& fits) {
            FBInkOTFit fit {};
            const int result = fbink_print_ot(framebuffer_, text.c_str(),
                                              &measure_config, &config_, &fit);
            if (result < 0) {
                std::fprintf(stderr, "FBInk failed to measure popup text: %d\n", result);
                return false;
            }
            fits = fit.computed_lines == 1 &&
                   fit.bbox.width <= layout_.text_area.width;
            return true;
        };
        return wrap_text_by_width(message_, can_fit, lines_);
    }

    void update_scroll_limits() {
        layout_.visible_lines = std::max(1,
            layout_.text_area.height / std::max(1, line_height_));
        max_scroll_ = std::max(0, static_cast<int>(lines_.size()) -
                                   layout_.visible_lines);
        scroll_offset_ = std::min(scroll_offset_, max_scroll_);
    }

    bool draw_icon(const Rect& button, bool is_close, bool is_plus) {
        const int size = std::min(24, button.width / 2);
        const int thickness = std::max(2, size / 8);
        const int center_x = button.x + button.width / 2;
        const int center_y = button.y + button.height / 2;
        const int half = size / 2;
        const Rect horizontal {
            center_x - half, center_y - thickness / 2, size, thickness
        };
        if (!is_close) {
            if (!clear_rect(horizontal, true)) return false;
            return !is_plus || clear_rect({
                center_x - thickness / 2, center_y - half, thickness, size
            }, true);
        }

        for (int offset = 0; offset < size; offset += 2) {
            if (!clear_rect({
                    center_x - half + offset - thickness / 2,
                    center_y - half + offset - thickness / 2,
                    thickness,
                    thickness
                }, true) ||
                !clear_rect({
                    center_x - half + offset - thickness / 2,
                    center_y + half - offset - thickness / 2,
                    thickness,
                    thickness
                }, true)) {
                return false;
            }
        }
        return true;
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
            std::fprintf(stderr, "FBInk failed to clear popup region\n");
            return false;
        }
        return true;
    }

    bool border(const Rect& rect, int thickness) {
        if (rect.width < thickness * 2 || rect.height < thickness * 2) return true;
        return clear_rect({rect.x, rect.y, rect.width, thickness}, true) &&
               clear_rect({rect.x, rect.y + rect.height - thickness,
                           rect.width, thickness}, true) &&
               clear_rect({rect.x, rect.y, thickness, rect.height}, true) &&
               clear_rect({rect.x + rect.width - thickness, rect.y,
                           thickness, rect.height}, true);
    }

    bool draw_line(const std::string& text, int x, int y, int width,
                   bool inverted = false) {
        if (font_manager_.uses_open_type()) {
            FBInkOTConfig line_config = ot_config_;
            line_config.margins.top = static_cast<short>(y);
            line_config.margins.bottom = static_cast<short>(
                static_cast<int>(state_.screen_height) - y - line_height_);
            line_config.margins.left = static_cast<short>(x);
            line_config.margins.right = static_cast<short>(
                static_cast<int>(state_.screen_width) - x - width);
            line_config.size_px = static_cast<unsigned short>(font_size_px_);
            line_config.is_centered = true;
            FBInkConfig text_config = config_;
            text_config.is_inverted = inverted;
            return fbink_print_ot(framebuffer_, text.c_str(), &line_config,
                                  &text_config, nullptr) >= 0;
        }

        FBInkConfig line_config = config_;
        line_config.halign = NONE;
        line_config.valign = NONE;
        line_config.is_centered = false;
        line_config.is_inverted = inverted;
        const int text_width = text_columns(text) * cell_width_;
        const int centered_x = x + std::max(0, (width - text_width) / 2);
        line_config.col = static_cast<short>(centered_x / cell_width_);
        line_config.hoffset = static_cast<short>(centered_x % cell_width_);
        line_config.row = static_cast<short>(y /
            std::max(1, static_cast<int>(state_.glyph_height) * config_.fontmult));
        return fbink_print(framebuffer_, text.c_str(), &line_config) >= 0;
    }

    bool draw_scrollbar() {
        if (max_scroll_ <= 0) return true;
        if (!clear_rect(layout_.scrollbar, false)) return false;
        const int track_width = std::max(3, layout_.scrollbar.width / 4);
        const int track_x = layout_.scrollbar.x + (layout_.scrollbar.width - track_width) / 2;
        if (!clear_rect({track_x, layout_.scrollbar.y, track_width,
                         layout_.scrollbar.height}, true)) return false;

        const int thumb_height = std::min(layout_.scrollbar.height,
            std::max(18, layout_.scrollbar.height * layout_.visible_lines /
                         static_cast<int>(lines_.size())));
        const int travel = layout_.scrollbar.height - thumb_height;
        const int thumb_y = layout_.scrollbar.y +
            (travel * scroll_offset_) / std::max(1, max_scroll_);
        return clear_rect({layout_.scrollbar.x + 2, thumb_y,
                           std::max(1, layout_.scrollbar.width - 4),
                           thumb_height}, true);
    }

    bool draw() {
        if (!clear_rect(layout_.popup, false) || !border(layout_.popup, 3) ||
            !border(layout_.close_button, 2) ||
            !border(layout_.font_decrease_button, 2) ||
            !border(layout_.font_increase_button, 2)) {
            std::fprintf(stderr, "Failed to draw popup frame\n");
            return false;
        }
        if (!draw_icon(layout_.close_button, true, false) ||
            !draw_icon(layout_.font_decrease_button, false, false) ||
            !draw_icon(layout_.font_increase_button, false, true)) {
            std::fprintf(stderr, "Failed to draw popup controls\n");
            return false;
        }

        if (!clear_rect(layout_.text_area, false)) return false;
        const int count = std::min(layout_.visible_lines,
            static_cast<int>(lines_.size()) - scroll_offset_);
        const int block_height = count * line_height_;
        const int first_y = layout_.text_area.y +
            std::max(0, (layout_.text_area.height - block_height) / 2);
        for (int i = 0; i < count; ++i) {
            const std::string& line = lines_[static_cast<size_t>(scroll_offset_ + i)];
            if (!draw_line(line, layout_.text_area.x,
                           first_y + i * line_height_,
                           layout_.text_area.width)) {
                std::fprintf(stderr, "Failed to draw popup text\n");
                return false;
            }
        }
        if (!draw_scrollbar()) {
            std::fprintf(stderr, "Failed to draw popup scrollbar\n");
            return false;
        }
        if (fbink_refresh(framebuffer_, static_cast<unsigned short>(layout_.popup.y),
                          static_cast<unsigned short>(layout_.popup.x),
                          static_cast<unsigned short>(layout_.popup.width),
                          static_cast<unsigned short>(layout_.popup.height),
                          &config_) < 0) {
            std::fprintf(stderr, "Failed to refresh popup on the e-ink display\n");
            return false;
        }
        return true;
    }

    int framebuffer_;
    FBInkConfig& config_;
    FBInkState state_;
    FontManager& font_manager_;
    FontSizeConfig& font_size_config_;
    FBInkOTConfig& ot_config_;
    std::string message_;
    std::vector<std::string> lines_;
    PopupLayout layout_;
    ScreenSnapshot snapshot_;
    int cell_width_ = 1;
    int line_height_ = 1;
    int font_size_px_ = 2;
    int max_columns_ = 1;
    int scroll_offset_ = 0;
    int max_scroll_ = 0;
};

} // namespace translate_plugin
