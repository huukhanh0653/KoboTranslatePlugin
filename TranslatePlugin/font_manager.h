#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <vector>

extern "C" {
#include "fbink.h"
}

namespace translate_plugin {

class FontManager {
public:
    explicit FontManager(int screen_dpi)
        : size_px_(screen_dpi > 0 ? std::max(25, std::min(42, screen_dpi / 10)) : 24) {}

    bool load(FBInkOTConfig& ot_config,
              const std::string& requested_file_name = {}) {
        const bool has_requested_file = !requested_file_name.empty();
        const std::string family = has_requested_file
            ? std::string() : selected_family();
        const std::string path = has_requested_file
            ? find_font(family, requested_file_name)
            : find_font(family);
        if (path.empty()) {
            if (has_requested_file) {
                std::fprintf(stderr,
                    "Requested font file '%s' is unavailable under /mnt/onboard/fonts; using UTF-8 Unifont fallback\n",
                    requested_file_name.c_str());
            } else if (!family.empty()) {
                std::fprintf(stderr,
                    "Selected Kobo font '%s' is unavailable as a custom font; using UTF-8 Unifont fallback\n",
                    family.c_str());
            }
            return false;
        }

        if (fbink_add_ot_font_v2(path.c_str(), FNT_REGULAR, &ot_config) < 0) {
            std::fprintf(stderr, "Could not load Kobo font file: %s\n", path.c_str());
            return false;
        }
        font_path_ = path;
        return true;
    }

    bool uses_open_type() const { return !font_path_.empty(); }
    int size_px() const { return size_px_; }

private:
    static std::string trim(std::string value) {
        const size_t first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        const size_t last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    static std::string selected_family() {
        const char* config_paths[] = {
            "/mnt/onboard/.kobo/Kobo/Kobo eReader.conf",
            "/mnt/onboard/.kobo/Kobo eReader.conf"
        };
        for (const char* path : config_paths) {
            std::ifstream config(path);
            std::string line;
            while (std::getline(config, line)) {
                const size_t separator = line.find('=');
                if (separator == std::string::npos) continue;
                if (trim(line.substr(0, separator)) == "readingFontFamily") {
                    return trim(line.substr(separator + 1));
                }
            }
        }
        return {};
    }

    static std::string normalized(std::string value) {
        std::string result;
        for (unsigned char ch : value) {
            if (std::isalnum(ch)) result.push_back(static_cast<char>(std::tolower(ch)));
        }
        return result;
    }

    static std::string lowercased(std::string value) {
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        return value;
    }

    static std::string find_font(const std::string& family,
                                 const std::string& requested_file_name = {}) {
        if (family.empty() && requested_file_name.empty()) return {};
        const size_t separator = requested_file_name.find_last_of("/\\");
        const std::string requested_name = requested_file_name.substr(
            separator == std::string::npos ? 0 : separator + 1);
        if (!requested_file_name.empty() && requested_name.empty()) return {};
        const bool match_file_name = !requested_name.empty();
        const std::string target = normalized(
            match_file_name ? requested_name : family);
        const char* root = "/mnt/onboard/fonts";
        std::vector<std::string> pending {root};
        std::string best_match;
        int best_score = 5;
        for (size_t index = 0; index < pending.size(); ++index) {
            DIR* directory = opendir(pending[index].c_str());
            if (!directory) continue;
            struct dirent* entry;
            while ((entry = readdir(directory)) != nullptr) {
                const std::string name(entry->d_name);
                if (name == "." || name == "..") continue;
                const std::string path = pending[index] + "/" + name;
                bool is_directory = entry->d_type == DT_DIR;
                if (entry->d_type == DT_UNKNOWN) {
                    struct stat info {};
                    is_directory = lstat(path.c_str(), &info) == 0 &&
                                   S_ISDIR(info.st_mode);
                }
                if (is_directory && pending.size() < 128) {
                    pending.push_back(path);
                    continue;
                }
                const size_t dot = name.find_last_of('.');
                if (dot == std::string::npos) continue;
                std::string extension = name.substr(dot);
                std::transform(extension.begin(), extension.end(), extension.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                if (extension != ".ttf" && extension != ".otf") continue;

                if (match_file_name) {
                    if (lowercased(name) == lowercased(requested_name)) {
                        best_match = path;
                        closedir(directory);
                        return best_match;
                    }
                    continue;
                }

                const std::string base_name = normalized(name.substr(0, dot));
                const std::string directory_name = normalized(pending[index]);
                int score = 5;
                if (base_name == target) score = 0;
                else if (base_name.find(target) == 0) {
                    const std::string suffix = base_name.substr(target.size());
                    score = suffix == "regular" || suffix == "book" ||
                            suffix == "roman" || suffix == "normal" ? 1 : 2;
                } else if (base_name.find(target) != std::string::npos) score = 3;
                else if (directory_name.find(target) != std::string::npos) score = 4;
                if (score < best_score) {
                    best_match = path;
                    best_score = score;
                }
            }
            closedir(directory);
        }
        return best_match;
    }

    int size_px_;
    std::string font_path_;
};

} // namespace translate_plugin
