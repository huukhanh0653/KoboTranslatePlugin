#pragma once

#include "settings.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Point { int x, y; };

struct Rectangle {
    int x, y, width, height;
    bool contains(Point point) const;
};

struct Gesture { Point start, end; };

class Canvas {
public:
    Canvas(int width, int height, uint8_t background);
    void fill(Rectangle area, uint8_t gray);
    void blend(int x, int y, uint8_t gray, uint8_t coverage);
    const std::vector<uint8_t>& pixels() const { return pixels_; }

private:
    int width_, height_;
    std::vector<uint8_t> pixels_;
};

class ReaderFont {
public:
    ReaderFont(const Settings::Reader& settings, const ReaderStyle& style, int dpi, int referenceDpi);
    ~ReaderFont();

    int lineHeight() const;
    int textWidth(const std::u32string& text) const;
    std::vector<std::u32string> wrap(const std::string& text, int maximumWidth) const;
    void draw(Canvas& canvas, const std::u32string& text, int x, int top, uint8_t gray,
              Rectangle clip) const;

private:
    struct Fonts;
    std::unique_ptr<Fonts> fonts_;
};

class TranslationPopup {
public:
    enum class Action { None, Redraw, Close };

    TranslationPopup(const Settings::Popup& settings, const ReaderFont& font,
                     int screenWidth, int screenHeight, int dpi, bool darkMode);

    void setContent(const std::string& source, const std::string& sourceLanguage,
                    const std::string& result, const std::string& targetLanguage);
    Rectangle bounds() const { return bounds_; }
    Canvas render() const;
    Action handle(Gesture gesture);
    bool scrollable() const { return maximumOffset_ > 0; }

private:
    struct Line {
        std::u32string text;
        int top;
        bool label;
    };

    Rectangle onScreen(Rectangle local) const;
    Rectangle thumb() const;

    const Settings::Popup& settings_;
    const ReaderFont& font_;
    int screenWidth_, screenHeight_, padding_, border_, sectionGap_, scrollbarWidth_, minimumThumbHeight_,
        swipeThreshold_;
    uint8_t background_, foreground_, secondary_, panel_;
    Rectangle bounds_{}, closeButton_{}, viewport_{}, scrollbar_{};
    std::vector<Line> lines_;
    int offset_ = 0, maximumOffset_ = 0, resultTop_ = 0;
};
