#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace translate_plugin {

struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool contains(int px, int py) const {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
};

struct PopupLayout {
    Rect popup;
    Rect close_button;
    Rect source_selector;
    Rect target_selector;
    Rect translate_button;
    Rect search_field;
    Rect result_area;
    Rect scrollbar;
    Rect keyboard_area;
    int padding = 12;
    int line_height = 1;
    int result_row_height = 1;
    int visible_results = 1;
    int key_height = 1;

    static PopupLayout create(int screen_width, int screen_height,
                              int line_height) {
        PopupLayout result;
        result.line_height = std::max(1, line_height);
        result.padding = std::max(14, screen_width / 36);

        const int margin_x = std::max(12, screen_width / 48);
        const int popup_width = std::min(screen_width - margin_x * 2,
                                         screen_width * 95 / 100);
        const int margin_y = std::max(12, screen_height / 48);
        const int popup_height = std::min(screen_height - margin_y * 2,
                                          screen_height * 84 / 100);
        result.popup = {
            (screen_width - popup_width) / 2,
            (screen_height - popup_height) / 2,
            popup_width,
            popup_height
        };

        const int control_size = std::max(
            48, std::min(96, result.line_height));
        result.close_button = {
            result.popup.x + popup_width - result.padding - control_size,
            result.popup.y + result.padding,
            control_size,
            control_size
        };

        const int header_height = std::max(control_size, result.line_height + 8);
        const int label_width = std::max(112, popup_width / 4);
        const int row_height = std::max(58, result.line_height + 8);
        const int row_gap = std::max(12, result.padding / 2);
        const int selector_x = result.popup.x + result.padding + label_width;
        const int selector_width = std::max(
            1, popup_width - result.padding * 2 - label_width);
        const int first_row_y = result.popup.y + result.padding +
                                header_height + row_gap;
        result.source_selector = {
            selector_x, first_row_y, selector_width, row_height
        };
        result.target_selector = {
            selector_x, first_row_y + row_height + row_gap,
            selector_width, row_height
        };

        const int button_width = std::max(150, popup_width / 4);
        const int button_height = std::max(58, result.line_height + 8);
        result.translate_button = {
            result.popup.x + popup_width - result.padding - button_width,
            result.popup.y + popup_height - result.padding - button_height,
            button_width,
            button_height
        };

        const int search_height = std::max(48, result.line_height + 4);
        result.search_field = {
            result.popup.x + result.padding,
            result.popup.y + result.padding + header_height + row_gap,
            popup_width - result.padding * 2,
            search_height
        };

        result.key_height = std::max(48, result.line_height + 6);
        const int key_gap = 6;
        const int keyboard_height = result.key_height * 4 + key_gap * 3;
        result.keyboard_area = {
            result.popup.x + result.padding,
            result.popup.y + popup_height - result.padding - keyboard_height,
            popup_width - result.padding * 2,
            keyboard_height
        };

        const int list_top = result.search_field.y +
                             result.search_field.height + row_gap;
        const int list_bottom = result.keyboard_area.y - row_gap;
        const int scrollbar_width = 12;
        result.result_row_height = std::max(42, result.line_height);
        result.result_area = {
            result.popup.x + result.padding,
            list_top,
            std::max(1, popup_width - result.padding * 2 - scrollbar_width - 6),
            std::max(1, list_bottom - list_top)
        };
        result.scrollbar = {
            result.result_area.x + result.result_area.width + 6,
            result.result_area.y,
            scrollbar_width,
            result.result_area.height
        };
        result.visible_results = std::max(
            1, result.result_area.height / result.result_row_height);
        return result;
    }
};

inline bool point_in_rect(int x, int y, const Rect& rect) {
    return rect.contains(x, y);
}

struct KeyboardKey {
    enum class Action {
        Character,
        Space,
        Backspace,
        Clear,
        Back
    };

    std::string label;
    std::string value;
    Rect bounds;
    Action action = Action::Character;
};

inline std::vector<KeyboardKey> keyboard_keys(const PopupLayout& layout) {
    const int gap = 6;
    const int key_width = (layout.keyboard_area.width - gap * 9) / 10;
    const int row_step = layout.key_height + gap;
    const int first_y = layout.keyboard_area.y;
    std::vector<KeyboardKey> keys;

    const auto add_letter_row = [&](const std::string& letters, int row,
                                    int width, int left) {
        const int total_width = static_cast<int>(letters.size()) * width +
                                (static_cast<int>(letters.size()) - 1) * gap;
        int x = layout.keyboard_area.x + (layout.keyboard_area.width - total_width) / 2;
        if (row == 0) x = left;
        for (char letter : letters) {
            const std::string value(1, letter);
            keys.push_back({value, value,
                            {x, first_y + row * row_step, width,
                             layout.key_height},
                            KeyboardKey::Action::Character});
            x += width + gap;
        }
    };

    add_letter_row("qwertyuiop", 0, key_width,
                   layout.keyboard_area.x);
    add_letter_row("asdfghjkl", 1, key_width,
                   layout.keyboard_area.x);

    const int third_width = key_width;
    const int third_total = 7 * third_width + 7 * gap + key_width * 2;
    int x = layout.keyboard_area.x + (layout.keyboard_area.width - third_total) / 2;
    for (char letter : std::string("zxcvbnm")) {
        const std::string value(1, letter);
        keys.push_back({value, value,
                        {x, first_y + 2 * row_step, third_width,
                         layout.key_height},
                        KeyboardKey::Action::Character});
        x += third_width + gap;
    }
    keys.push_back({"Del", {}, {x, first_y + 2 * row_step,
                                key_width * 2, layout.key_height},
                    KeyboardKey::Action::Backspace});

    const int bottom_y = first_y + 3 * row_step;
    const int bottom_gap = gap;
    const int space_width = key_width * 4;
    const int clear_width = key_width * 2;
    const int back_width = key_width * 2;
    const int bottom_width = space_width + clear_width + back_width +
                             bottom_gap * 2;
    x = layout.keyboard_area.x + (layout.keyboard_area.width - bottom_width) / 2;
    keys.push_back({"Space", " ", {x, bottom_y, space_width,
                                   layout.key_height},
                    KeyboardKey::Action::Space});
    x += space_width + bottom_gap;
    keys.push_back({"Clear", {}, {x, bottom_y, clear_width,
                                  layout.key_height},
                    KeyboardKey::Action::Clear});
    x += clear_width + bottom_gap;
    keys.push_back({"Back", {}, {x, bottom_y, back_width,
                                 layout.key_height},
                    KeyboardKey::Action::Back});
    return keys;
}

} // namespace translate_plugin
