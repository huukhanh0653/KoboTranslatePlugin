#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>

namespace translate_plugin {

class FontSizeConfig {
public:
    static constexpr int kMinimumSizePx = 48;
    static constexpr int kMaximumSizePx = 96;
    static constexpr int kOpenTypeStepPx = 1;

    explicit FontSizeConfig(int size_px)
        : size_px_(clamp_size(size_px)) {}

    static int initial_popup_size_px(int reader_size_px, int decrease_step_px) {
        return clamp_size(reader_size_px - std::max(1, decrease_step_px));
    }

    static int reader_size_px(int fallback_size_px) {
        const char* config_paths[] = {
            "/mnt/onboard/.kobo/Kobo/Kobo eReader.conf",
            "/mnt/onboard/.kobo/Kobo eReader.conf"
        };
        for (const char* path : config_paths) {
            std::ifstream config(path);
            std::string line;
            while (std::getline(config, line)) {
                const size_t separator = line.find('=');
                if (separator == std::string::npos ||
                    trim(line.substr(0, separator)) != "readingFontSize") {
                    continue;
                }

                const std::string value = trim(line.substr(separator + 1));
                char* end = nullptr;
                const float size = std::strtof(value.c_str(), &end);
                if (end != value.c_str() && *end == '\0' &&
                    std::isfinite(size) && size >= 8.0f && size <= 90.0f) {
                    return static_cast<int>(std::lround(size));
                }
            }
        }
        return fallback_size_px;
    }

    int size_px() const { return size_px_; }

    bool change_by(int delta_px) {
        const int next_size = clamp_size(size_px_ + delta_px);
        if (next_size == size_px_) return false;
        size_px_ = next_size;
        return true;
    }

    void set_size_px(int size_px) {
        size_px_ = clamp_size(size_px);
    }

    int estimated_glyph_width_px() const {
        return std::max(4, size_px_ / 2);
    }

    int line_height_px() const {
        return std::max(10, size_px_ * 135 / 100);
    }

    static int maximum_line_height_px() {
        return kMaximumSizePx * 135 / 100;
    }

    uint8_t fbink_font_multiplier(int glyph_height) const {
        const int multiplier = (size_px_ + glyph_height / 2) /
                               std::max(1, glyph_height);
        return static_cast<uint8_t>(std::max(1, std::min(255, multiplier)));
    }

private:
    static int clamp_size(int size_px) {
        return std::max(kMinimumSizePx, std::min(kMaximumSizePx, size_px));
    }

    static std::string trim(std::string value) {
        const size_t first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        const size_t last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    int size_px_;
};

} // namespace translate_plugin
