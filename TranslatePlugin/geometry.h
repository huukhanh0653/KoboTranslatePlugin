#pragma once

#include <algorithm>
#include <cstdint>

namespace translate_plugin
{

    struct Rect
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;

        bool contains(int px, int py) const
        {
            return px >= x && py >= y && px < x + width && py < y + height;
        }
    };

    struct PopupLayout
    {
        Rect popup;
        Rect close_button;
        Rect font_decrease_button;
        Rect font_increase_button;
        Rect source_language_button;
        Rect target_language_button;
        Rect text_area;
        Rect scrollbar;
        int line_height = 1;
        int cell_width = 1;
        int visible_lines = 10;

        static PopupLayout create(int screen_width, int screen_height,
                                  int cell_width, int line_height,
                                  int total_lines, int maximum_line_height)
        {
            PopupLayout result;
            result.cell_width = std::max(1, cell_width);
            result.line_height = std::max(1, line_height);

            const int margin_x = std::max(12, screen_width / 48);
            const int popup_width = std::min(screen_width - margin_x * 2,
                                             screen_width * 95 / 100);
            const int popup_max_height = screen_height * 78 / 100;
            const int padding = std::max(12, screen_width / 40);
            const int button_size = std::max(40, std::min(64, screen_width / 16));
            const int scrollbar_width = std::max(16, screen_width / 70);
            const int scrollbar_gap = padding / 2;
            const int text_side_margin = std::max(
                padding, scrollbar_width + scrollbar_gap + 3);
            const int header_height = button_size + padding;
            const int footer_height = std::max(button_size,
                                               maximum_line_height + padding / 2);
            const int content_width = std::max(
                1, popup_width - text_side_margin * 2);
            const int content_height = std::max(result.line_height * 2,
                                                popup_max_height - header_height - padding * 2);
            result.visible_lines = std::max(1, content_height / result.line_height);

            const int natural_height = header_height + padding * 2 +
                                       std::min(total_lines, result.visible_lines) * result.line_height;
            const int minimum_height = header_height + padding * 2 + maximum_line_height;
            int popup_height = std::min(popup_max_height,
                                        std::max({screen_height * 18 / 100, natural_height, minimum_height}));
            if (((screen_height - popup_height) & 1) != 0 && popup_height > 1)
            {
                --popup_height;
            }

            result.popup = {
                (screen_width - popup_width) / 2,
                (screen_height - popup_height) / 2,
                popup_width,
                popup_height};
            result.close_button = {
                result.popup.x + padding,
                result.popup.y + padding,
                button_size,
                button_size};
            const int font_button_size = std::min(button_size, 48);
            const int font_button_gap = std::max(4, padding / 3);
            result.font_increase_button = {
                result.popup.x + popup_width - padding - font_button_size,
                result.popup.y + padding,
                font_button_size,
                font_button_size};
            result.font_decrease_button = {
                result.font_increase_button.x - font_button_gap - font_button_size,
                result.font_increase_button.y,
                font_button_size,
                font_button_size};
            const int selector_gap = std::max(4, padding / 3);
            const int available_selector_width = std::max(1,
                                                          result.font_decrease_button.x - selector_gap -
                                                              (result.close_button.x + button_size + selector_gap));
            const int original_selector_width =
                std::max(1, (popup_width - padding * 2 - selector_gap) / 2);
            const int selector_width = std::max(1, std::min(
                                                       original_selector_width / 2,
                                                       (available_selector_width - selector_gap) / 2));
            const int selector_height = std::max(1, std::min(button_size,
                                                             std::max(32, footer_height / 2)));
            const int selector_group_width = selector_width * 2 + selector_gap;
            const int selector_group_x = result.close_button.x + button_size +
                                         selector_gap + std::max(0, (available_selector_width - selector_group_width) / 2);
            const int selector_y = result.close_button.y +
                                   (button_size - selector_height) / 2;
            result.source_language_button = {
                selector_group_x,
                selector_y,
                selector_width,
                selector_height};
            result.target_language_button = {
                result.source_language_button.x + selector_width + selector_gap,
                selector_y,
                selector_width,
                selector_height};
            const int text_y = result.close_button.y + button_size + padding / 2;
            result.text_area = {
                result.popup.x + text_side_margin,
                text_y,
                content_width,
                std::max(1, result.popup.y + popup_height - padding - text_y)};
            result.scrollbar = {
                result.text_area.x + result.text_area.width + scrollbar_gap,
                result.text_area.y,
                scrollbar_width,
                result.text_area.height};
            result.visible_lines = std::max(1, result.text_area.height / result.line_height);
            return result;
        }
    };

    inline bool point_in_rect(int x, int y, const Rect &rect, int padding = 0)
    {
        return x >= rect.x - padding && y >= rect.y - padding &&
               x < rect.x + rect.width + padding &&
               y < rect.y + rect.height + padding;
    }

} // namespace translate_plugin
