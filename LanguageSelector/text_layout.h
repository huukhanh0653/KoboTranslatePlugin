#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace std;

namespace translate_plugin {

struct CodePoint {
    uint32_t value;
    std::string bytes;
};

inline std::vector<CodePoint> decode_utf8(const std::string& text) {
    std::vector<CodePoint> points;
    for (size_t i = 0; i < text.size();) {
        const unsigned char first = static_cast<unsigned char>(text[i]);
        uint32_t value = 0xFFFD;
        size_t length = 1;
        if (first < 0x80) {
            value = first;
        } else if ((first & 0xE0) == 0xC0 && i + 1 < text.size()) {
            value = first & 0x1F;
            length = 2;
        } else if ((first & 0xF0) == 0xE0 && i + 2 < text.size()) {
            value = first & 0x0F;
            length = 3;
        } else if ((first & 0xF8) == 0xF0 && i + 3 < text.size()) {
            value = first & 0x07;
            length = 4;
        }

        bool valid = length > 1;
        for (size_t offset = 1; valid && offset < length; ++offset) {
            const unsigned char next = static_cast<unsigned char>(text[i + offset]);
            if ((next & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            value = (value << 6) | (next & 0x3F);
        }
        if (length == 1 && first < 0x80) valid = true;
        if (valid && ((length == 2 && value < 0x80) ||
                      (length == 3 && value < 0x800) ||
                      (length == 4 && value < 0x10000) ||
                      value > 0x10FFFF ||
                      (value >= 0xD800 && value <= 0xDFFF))) {
            valid = false;
        }

        if (valid) {
            points.push_back({value, text.substr(i, length)});
            i += length;
        } else {
            points.push_back({0xFFFD, "\xEF\xBF\xBD"});
            ++i;
        }
    }
    return points;
}

inline int codepoint_columns(uint32_t value) {
    if ((value >= 0x1100 && value <= 0x11FF) ||
        (value >= 0x2E80 && value <= 0xA4CF) ||
        (value >= 0xAC00 && value <= 0xD7AF) ||
        (value >= 0xF900 && value <= 0xFAFF) ||
        (value >= 0xFE10 && value <= 0xFE6F) ||
        (value >= 0xFF00 && value <= 0xFF60) ||
        (value >= 0x1F300 && value <= 0x1FAFF)) {
        return 2;
    }
    return 1;
}

inline int text_columns(const std::string& text) {
    int columns = 0;
    for (const CodePoint& point : decode_utf8(text)) {
        if (point.value != '\r' && point.value != '\n') {
            columns += codepoint_columns(point.value);
        }
    }
    return columns;
}

inline std::vector<std::string> wrap_text(const std::string& input, int max_columns) {
    const std::vector<CodePoint> points = decode_utf8(input);
    std::vector<std::string> lines;
    std::string line;
    int columns = 0;
    max_columns = std::max(1, max_columns);

    const auto trim_trailing_whitespace = [](std::string& text) {
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
            text.pop_back();
        }
    };
    const auto trim_leading_whitespace = [](std::string& text) {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
            text.erase(text.begin());
        }
    };
    const auto push_line = [&]() {
        trim_trailing_whitespace(line);
        lines.push_back(line);
        line.clear();
        columns = 0;
    };

    for (size_t i = 0; i < points.size(); ++i) {
        const uint32_t cp = points[i].value;

        if (cp == '\n') {
            push_line();
            continue;
        }

        if (cp == '\r') continue;

        const int width = codepoint_columns(cp);

        if (cp == ' ' || cp == '\t') {
            if (line.empty()) continue;
            if (columns + width > max_columns) {
                push_line();
                continue;
            }
        } else {
            while (!line.empty() && columns + width > max_columns) {
                const size_t break_at = line.find_last_of(" \t");
                if (break_at != std::string::npos) {
                    std::string remainder = line.substr(break_at + 1);
                    line.resize(break_at);
                    push_line();
                    line = std::move(remainder);
                    trim_leading_whitespace(line);
                    columns = text_columns(line);
                } else {
                    push_line();
                }
            }
        }

        line += points[i].bytes;
        columns += width;
    }

    if (!line.empty() || lines.empty() || (!points.empty() && points.back().value == '\n')) {
        push_line();
    }
    return lines;
}

template <typename CanFit>
inline bool wrap_text_by_width(const std::string& input, CanFit can_fit,
                               std::vector<std::string>& lines) {
    const std::vector<CodePoint> points = decode_utf8(input);
    std::string line;
    std::string pending_whitespace;
    lines.clear();

    const auto push_line = [&]() {
        lines.push_back(line);
        line.clear();
    };
    const auto append_split_word = [&](const std::string& word) {
        for (const CodePoint& point : decode_utf8(word)) {
            std::string candidate = line + point.bytes;
            bool fits = false;
            if (!can_fit(candidate, fits)) return false;
            if (!fits && !line.empty()) {
                push_line();
                candidate = point.bytes;
                if (!can_fit(candidate, fits)) return false;
            }
            line += point.bytes;
        }
        return true;
    };

    for (size_t i = 0; i < points.size();) {
        const uint32_t cp = points[i].value;
        if (cp == '\r') {
            ++i;
            continue;
        }
        if (cp == '\n') {
            pending_whitespace.clear();
            push_line();
            ++i;
            continue;
        }
        if (cp == ' ' || cp == '\t') {
            if (!line.empty()) pending_whitespace += points[i].bytes;
            ++i;
            continue;
        }

        std::string word;
        while (i < points.size() && points[i].value != '\r' &&
               points[i].value != '\n' && points[i].value != ' ' &&
               points[i].value != '\t') {
            word += points[i].bytes;
            ++i;
        }

        std::string candidate = line + pending_whitespace + word;
        bool fits = false;
        if (!can_fit(candidate, fits)) return false;
        if (fits) {
            line = std::move(candidate);
        } else {
            if (!line.empty()) push_line();
            if (!can_fit(word, fits)) return false;
            if (fits) {
                line = std::move(word);
            } else if (!append_split_word(word)) {
                return false;
            }
        }
        pending_whitespace.clear();
    }

    if (!line.empty() || lines.empty() || (!points.empty() && points.back().value == '\n')) {
        push_line();
    }
    return true;
}

} // namespace translate_plugin
