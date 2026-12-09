#include "popup.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <limits>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace {

std::u32string utf32(std::string_view text) {
    std::u32string result;
    size_t position = 0;
    while (position < text.size()) {
        const auto first = static_cast<unsigned char>(text[position++]);
        if (first < 0x80) {
            if (first == '\r' && position < text.size() && text[position] == '\n') continue;
            result.push_back(first == '\r' ? U'\n' : first == '\t' ? U' ' : first);
            continue;
        }
        int extra = first >= 0xF0 && first <= 0xF4 ? 3 : first >= 0xE0 && first <= 0xEF ? 2
                                                    : first >= 0xC2 && first <= 0xDF ? 1 : 0;
        char32_t value = extra == 0 ? 0 : first & (0x7F >> (extra + 1));
        const auto start = position;
        for (int index = 0; index < extra; ++index) {
            if (position == text.size() || (static_cast<unsigned char>(text[position]) & 0xC0) != 0x80) break;
            value = (value << 6) | (static_cast<unsigned char>(text[position++]) & 0x3F);
        }
        constexpr char32_t minimum[] = {0x80, 0x80, 0x800, 0x10000};
        if (extra == 0 || position - start != static_cast<size_t>(extra) || value < minimum[extra] ||
            value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
            value = U'\uFFFD';
        }
        result.push_back(value);
    }
    return result;
}

std::string familyKey(std::string_view name) {
    std::string result;
    for (unsigned char character : name) {
        if (std::isalnum(character)) result.push_back(static_cast<char>(std::tolower(character)));
    }
    return result;
}

std::string sectionLabel(const std::string& heading, const std::string& language) {
    return language.empty() ? heading : heading + "  ·  " + language;
}

}  // namespace

bool Rectangle::contains(Point point) const {
    return point.x >= x && point.y >= y && point.x < x + width && point.y < y + height;
}

Canvas::Canvas(int width, int height, uint8_t background)
    : width_(width), height_(height), pixels_(static_cast<size_t>(width) * height, background) {}

void Canvas::fill(Rectangle area, uint8_t gray) {
    const int left = std::clamp(area.x, 0, width_);
    const int right = std::clamp(area.x + area.width, left, width_);
    for (int y = std::max(area.y, 0); y < std::min(area.y + area.height, height_); ++y) {
        auto row = pixels_.begin() + static_cast<size_t>(y) * width_;
        std::fill(row + left, row + right, gray);
    }
}

void Canvas::blend(int x, int y, uint8_t gray, uint8_t coverage) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    auto& pixel = pixels_[static_cast<size_t>(y) * width_ + x];
    pixel = static_cast<uint8_t>((pixel * (255 - coverage) + gray * coverage + 127) / 255);
}

struct ReaderFont::Fonts {
    struct Glyph { FT_Face face; FT_UInt index; int advance; };
    FT_Library library = nullptr;
    FT_Face selected = nullptr;
    FT_Face fallback = nullptr;
    int height = 0, baseline = 0;
    mutable std::unordered_map<char32_t, Glyph> glyphs;

    Fonts() {
        if (FT_Init_FreeType(&library) != 0) throw std::runtime_error("Could not start FreeType");
    }

    ~Fonts() {
        if (selected) FT_Done_Face(selected);
        if (fallback) FT_Done_Face(fallback);
        FT_Done_FreeType(library);
    }

    void select(const std::vector<std::string>& directories, const std::string& family, int pixels) {
        if (family.empty()) return;
        const auto wanted = familyKey(family);
        for (const auto& directory : directories) {
            std::error_code error;
            for (std::filesystem::directory_iterator entry(directory, error), end;
                 !error && entry != end; entry.increment(error)) {
                const auto path = entry->path();
                const auto extension = familyKey(path.extension().string());
                if (extension != "ttf" && extension != "otf" && extension != "ttc") continue;
                FT_Face candidate = nullptr;
                for (FT_Long index = 0, faces = 1; index < faces; ++index) {
                    if (FT_New_Face(library, path.c_str(), index, &candidate) != 0) break;
                    faces = candidate->num_faces;
                    const bool matches = candidate->family_name && familyKey(candidate->family_name) == wanted;
                    const bool regular = !(candidate->style_flags & (FT_STYLE_FLAG_BOLD | FT_STYLE_FLAG_ITALIC));
                    if (matches && regular && FT_Set_Pixel_Sizes(candidate, 0, pixels) == 0) {
                        selected = candidate;
                        return;
                    }
                    FT_Done_Face(candidate);
                }
            }
        }
    }

    Glyph glyph(char32_t character) const {
        auto found = glyphs.find(character);
        if (found != glyphs.end()) return found->second;

        FT_Face face = selected ? selected : fallback;
        FT_UInt index = FT_Get_Char_Index(face, character);
        if (index == 0 && fallback && fallback != face) {
            face = fallback;
            index = FT_Get_Char_Index(face, character);
        }
        const int advance = FT_Load_Glyph(face, index, FT_LOAD_NO_BITMAP) == 0
            ? static_cast<int>((face->glyph->advance.x + 32) / 64) : 0;
        return glyphs.emplace(character, Glyph{face, index, advance}).first->second;
    }
};

ReaderFont::ReaderFont(const Settings::Reader& settings, const ReaderStyle& style, int dpi, int referenceDpi)
    : fonts_(std::make_unique<Fonts>()) {
    const double initialSize = style.fontSize > 0
        ? style.fontSize * settings.nickelSizeMultiplier
        : static_cast<double>(settings.fallbackFontPixels) * dpi / referenceDpi;
    const int pixels = static_cast<int>(std::lround(std::clamp(initialSize,
                               static_cast<double>(settings.minimumFontPixels),
                               static_cast<double>(settings.maximumFontPixels))));
    fonts_->select(settings.fontDirectories, style.family, pixels);
    if (!settings.fallbackFontFile.empty() &&
        FT_New_Face(fonts_->library, settings.fallbackFontFile.c_str(), 0, &fonts_->fallback) == 0 &&
        FT_Set_Pixel_Sizes(fonts_->fallback, 0, pixels) != 0) {
        FT_Done_Face(fonts_->fallback);
        fonts_->fallback = nullptr;
    }
    if (!fonts_->selected && !fonts_->fallback) {
        throw std::runtime_error("No usable reader font. Check reader.fallback_font_file.");
    }
    int descent = 0;
    for (auto* face : {fonts_->selected, fonts_->fallback}) {
        if (!face) continue;
        const auto metrics = face->size->metrics;
        fonts_->baseline = std::max(fonts_->baseline, static_cast<int>((metrics.ascender + 63) / 64));
        descent = std::max(descent, static_cast<int>((-metrics.descender + 63) / 64));
        fonts_->height = std::max(fonts_->height, static_cast<int>((metrics.height + 63) / 64));
    }
    fonts_->height = std::max(fonts_->height, fonts_->baseline + descent) + std::max(1, pixels / 8);
}

ReaderFont::~ReaderFont() = default;

int ReaderFont::lineHeight() const { return fonts_->height; }

int ReaderFont::textWidth(const std::u32string& text) const {
    int width = 0;
    for (char32_t character : text) width += fonts_->glyph(character).advance;
    return width;
}

std::vector<std::u32string> ReaderFont::wrap(const std::string& text, int maximumWidth) const {
    const auto characters = utf32(text);
    std::vector<std::u32string> lines;
    size_t start = 0;
    while (start < characters.size()) {
        size_t end = start;
        size_t lastSpace = start;
        int width = 0;
        while (end < characters.size() && characters[end] != U'\n') {
            if (characters[end] == U' ') lastSpace = end;
            const int advance = fonts_->glyph(characters[end]).advance;
            if (end > start && width + advance > maximumWidth) break;
            width += advance;
            ++end;
        }
        const bool wrapped = end < characters.size() && characters[end] != U'\n';
        if (wrapped && lastSpace > start) end = lastSpace;
        lines.push_back(characters.substr(start, end - start));
        start = end;
        if (wrapped) {
            while (start < characters.size() && characters[start] == U' ') ++start;
        } else {
            if (start < characters.size()) ++start;  // Preserve explicit empty lines.
        }
    }
    if (lines.empty() || (!characters.empty() && characters.back() == U'\n')) lines.emplace_back();
    return lines;
}

void ReaderFont::draw(Canvas& canvas, const std::u32string& text, int x, int top, uint8_t gray,
                      Rectangle clip) const {
    const int baseline = top + fonts_->baseline;
    for (char32_t character : text) {
        const auto glyph = fonts_->glyph(character);
        if (FT_Load_Glyph(glyph.face, glyph.index, FT_LOAD_NO_BITMAP) == 0 &&
            FT_Render_Glyph(glyph.face->glyph, FT_RENDER_MODE_NORMAL) == 0) {
            const auto& bitmap = glyph.face->glyph->bitmap;
            const int left = x + glyph.face->glyph->bitmap_left;
            const int firstRow = baseline - glyph.face->glyph->bitmap_top;
            for (unsigned row = 0; row < bitmap.rows; ++row) {
                const auto* source = bitmap.pitch >= 0 ? bitmap.buffer + row * bitmap.pitch
                    : bitmap.buffer + (bitmap.rows - 1 - row) * static_cast<unsigned>(-bitmap.pitch);
                for (unsigned column = 0; column < bitmap.width; ++column) {
                    const Point pixel{left + static_cast<int>(column), firstRow + static_cast<int>(row)};
                    if (!clip.contains(pixel)) continue;
                    uint8_t coverage = bitmap.pixel_mode == FT_PIXEL_MODE_MONO
                        ? ((source[column / 8] & (0x80 >> (column % 8))) ? 255 : 0)
                        : source[column];
                    canvas.blend(pixel.x, pixel.y, gray, coverage);
                }
            }
        }
        x += glyph.advance;
    }
}

TranslationPopup::TranslationPopup(const Settings::Popup& settings, const ReaderFont& font,
                                   int screenWidth, int screenHeight, int dpi, bool darkMode)
    : settings_(settings), font_(font), screenWidth_(screenWidth), screenHeight_(screenHeight) {
    const auto scale = [&](int value) {
        return std::max(1, static_cast<int>(std::lround(static_cast<double>(value) * dpi / settings.referenceDpi)));
    };
    padding_ = scale(settings.padding);
    border_ = scale(settings.border);
    sectionGap_ = scale(settings.sectionGap);
    scrollbarWidth_ = scale(settings.scrollbarWidth);
    minimumThumbHeight_ = scale(settings.minimumThumbHeight);
    swipeThreshold_ = scale(settings.swipeThreshold);
    background_ = darkMode ? 24 : 255;
    foreground_ = darkMode ? 245 : 18;
    secondary_ = darkMode ? 198 : 70;
    panel_ = darkMode ? 49 : 233;
}

void TranslationPopup::setContent(const std::string& source, const std::string& sourceLanguage,
                                  const std::string& result, const std::string& targetLanguage) {
    const auto sourceLabel = sectionLabel("Original", sourceLanguage);
    const auto resultLabel = sectionLabel("Translation", targetLanguage);
    const int largestWidth = screenWidth_ * settings_.maximumWidthPercent / 100;
    const int smallestWidth = screenWidth_ * settings_.minimumWidthPercent / 100;
    const int maximumHeight = screenHeight_ * settings_.maximumHeightPercent / 100;
    const int closeWidth = font_.textWidth(U"Close") + padding_;
    const int lineHeight = font_.lineHeight();
    const int closeHeight = lineHeight + padding_;
    const int viewportTop = 2 * padding_ + closeHeight;
    const int maximumViewportHeight = maximumHeight - viewportTop - padding_;
    const int baseGutter = 2 * padding_ + 2 * border_;
    if (largestWidth <= std::max(baseGutter + scrollbarWidth_ + sectionGap_, baseGutter + closeWidth) ||
        maximumViewportHeight < lineHeight) {
        throw std::runtime_error("Screen is too small for the configured popup and font");
    }

    const auto widestLine = [&](const std::string& text) {
        int width = 0;
        for (const auto& line : font_.wrap(text, std::numeric_limits<int>::max())) {
            width = std::max(width, font_.textWidth(line));
        }
        return width;
    };
    const int naturalWidth = std::max({widestLine(source), widestLine(result),
        font_.textWidth(utf32(sourceLabel)), font_.textWidth(utf32(resultLabel)), closeWidth});
    const int popupWidth = std::clamp(naturalWidth + baseGutter, smallestWidth, largestWidth);

    auto layOutLines = [&](int textWidth) {
        lines_.clear();
        int top = 0;
        auto section = [&](const std::string& label, const std::string& text) {
            for (const auto& line : font_.wrap(label, textWidth)) {
                lines_.push_back({line, top, true});
                top += lineHeight;
            }
            for (const auto& line : font_.wrap(text, textWidth)) {
                lines_.push_back({line, top, false});
                top += lineHeight;
            }
        };
        section(sourceLabel, source);
        top += sectionGap_;
        resultTop_ = top;
        section(resultLabel, result);
        return top;
    };

    int contentHeight = layOutLines(popupWidth - baseGutter);
    int scrollbarGutter = 0;
    if (contentHeight > maximumViewportHeight) {
        scrollbarGutter = scrollbarWidth_ + sectionGap_;
        if (popupWidth <= baseGutter + scrollbarGutter) {
            throw std::runtime_error("Screen is too narrow for the configured scrollbar");
        }
        contentHeight = layOutLines(popupWidth - baseGutter - scrollbarGutter);
    }
    const int viewportHeight = std::min(maximumViewportHeight, contentHeight);
    const int popupHeight = viewportTop + viewportHeight + padding_;

    bounds_ = {(screenWidth_ - popupWidth) / 2, (screenHeight_ - popupHeight) / 2, popupWidth, popupHeight};
    closeButton_ = {popupWidth - padding_ - closeWidth, padding_, closeWidth, closeHeight};
    viewport_ = {padding_ + border_, viewportTop, popupWidth - baseGutter - scrollbarGutter, viewportHeight};
    scrollbar_ = {popupWidth - padding_ - scrollbarWidth_, viewportTop, scrollbarWidth_, viewportHeight};
    maximumOffset_ = contentHeight - viewportHeight;
    offset_ = 0;
}

Rectangle TranslationPopup::onScreen(Rectangle local) const {
    local.x += bounds_.x;
    local.y += bounds_.y;
    return local;
}

Rectangle TranslationPopup::thumb() const {
    const int height = std::clamp(scrollbar_.height * scrollbar_.height / (scrollbar_.height + maximumOffset_),
                                  std::min(minimumThumbHeight_, scrollbar_.height), scrollbar_.height);
    const int travel = scrollbar_.height - height;
    return {scrollbar_.x, scrollbar_.y + static_cast<int>(1LL * travel * offset_ / maximumOffset_),
            scrollbar_.width, height};
}

Canvas TranslationPopup::render() const {
    Canvas canvas(bounds_.width, bounds_.height, background_);
    const int width = bounds_.width;
    const int height = bounds_.height;
    canvas.fill({0, 0, width, border_}, foreground_);
    canvas.fill({0, height - border_, width, border_}, foreground_);
    canvas.fill({0, 0, border_, height}, foreground_);
    canvas.fill({width - border_, 0, border_, height}, foreground_);
    canvas.fill(closeButton_, panel_);
    font_.draw(canvas, U"Close", closeButton_.x + padding_ / 2,
               closeButton_.y + padding_ / 2, foreground_, closeButton_);

    const int lineHeight = font_.lineHeight();
    const int shadedTop = std::clamp(resultTop_ - sectionGap_ / 2 - offset_, 0, viewport_.height);
    canvas.fill({viewport_.x, viewport_.y + shadedTop, viewport_.width, viewport_.height - shadedTop}, panel_);
    for (const auto& line : lines_) {
        const int relativeTop = line.top - offset_;
        if (relativeTop + lineHeight <= 0) continue;
        if (relativeTop >= viewport_.height) break;
        font_.draw(canvas, line.text, viewport_.x, viewport_.y + relativeTop,
                   line.label ? secondary_ : foreground_, viewport_);
    }
    if (scrollable()) {
        canvas.fill(scrollbar_, panel_);
        canvas.fill(thumb(), secondary_);
    }
    return canvas;
}

TranslationPopup::Action TranslationPopup::handle(Gesture gesture) {
    if (onScreen(closeButton_).contains(gesture.start) && onScreen(closeButton_).contains(gesture.end)) {
        return Action::Close;
    }
    if (!scrollable() || !bounds_.contains(gesture.start)) return Action::None;

    const int lineHeight = font_.lineHeight();
    const int delta = gesture.start.y - gesture.end.y;
    const int previous = offset_;
    if (onScreen(scrollbar_).contains(gesture.start)) {
        const auto currentThumb = onScreen(thumb());
        if (currentThumb.contains(gesture.start) && delta != 0) {
            const int travel = scrollbar_.height - currentThumb.height;
            if (travel > 0) offset_ -= static_cast<int>(1LL * delta * maximumOffset_ / travel);
        } else if (gesture.end.y < currentThumb.y) {
            offset_ -= viewport_.height - lineHeight;
        } else if (gesture.end.y >= currentThumb.y + currentThumb.height) {
            offset_ += viewport_.height - lineHeight;
        }
    } else if (onScreen(viewport_).contains(gesture.start) && std::abs(delta) >= swipeThreshold_) {
        offset_ += (delta > 0 ? 1 : -1) * std::max(lineHeight, std::abs(delta));
    }
    offset_ = std::clamp(offset_, 0, maximumOffset_);
    return offset_ == previous ? Action::None : Action::Redraw;
}
