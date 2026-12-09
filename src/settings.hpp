#pragma once

#include <string>
#include <vector>

inline constexpr char defaultConfigPath[] = "/mnt/onboard/.adds/kobo-translate/config.json";

struct ReaderStyle {
    std::string family;
    int fontSize;
    bool darkMode;
};

struct Settings {
    struct Google {
        std::string sourceLanguage, targetLanguage, certificateFile;
        int timeoutSeconds, maximumInputBytes;
    } google;

    struct Reader {
        std::string preferencesFile, databaseFile, fallbackFontFile;
        std::vector<std::string> fontDirectories;
        int fallbackFontPixels, minimumFontPixels, maximumFontPixels;
        double nickelSizeMultiplier;
    } reader;

    struct Popup {
        int referenceDpi, minimumWidthPercent, maximumWidthPercent, maximumHeightPercent;
        int padding, border, sectionGap, scrollbarWidth, minimumThumbHeight, swipeThreshold;
    } popup;

    struct Input {
        std::string deviceDirectory, touchDevice;
        std::vector<int> readerKeys;
    } input;

    static Settings load(const std::string& path);
};

class NickelPreferences {
public:
    explicit NickelPreferences(const Settings::Reader& settings) : settings_(settings) {}
    ReaderStyle read() const;

private:
    const Settings::Reader& settings_;
};
