#include "settings.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <json-c/json.h>
#include <memory>
#include <sqlite3.h>
#include <stdexcept>
#include <string_view>

namespace {

json_object* member(json_object* parent, const char* name, json_type type) {
    json_object* value = nullptr;
    if (!json_object_object_get_ex(parent, name, &value) || !json_object_is_type(value, type)) {
        throw std::runtime_error(std::string("Invalid or missing configuration field: ") + name);
    }
    return value;
}

std::string stringSetting(json_object* parent, const char* name) {
    return json_object_get_string(member(parent, name, json_type_string));
}

int integerSetting(json_object* parent, const char* name, int minimum, int maximum) {
    auto value = json_object_get_int64(member(parent, name, json_type_int));
    if (value < minimum || value > maximum) {
        throw std::runtime_error(std::string("Configuration field out of range: ") + name);
    }
    return static_cast<int>(value);
}

template <typename Value, typename ReadValue>
std::vector<Value> arraySetting(json_object* parent, const char* name, json_type type, ReadValue readValue) {
    auto* array = member(parent, name, json_type_array);
    std::vector<Value> result;
    for (size_t index = 0; index < json_object_array_length(array); ++index) {
        auto* entry = json_object_array_get_idx(array, index);
        if (!json_object_is_type(entry, type)) {
            throw std::runtime_error(std::string("Invalid configuration list: ") + name);
        }
        result.emplace_back(readValue(entry));
    }
    return result;
}

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \r\n\t");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \r\n\t") - first + 1);
}

int positiveInteger(std::string_view text) {
    if (text.empty()) return 0;
    int number = 0;
    auto result = std::from_chars(text.data(), text.data() + text.size(), number);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size()
        ? std::max(0, number) : 0;
}

void readBookStyle(const std::string& databaseFile, ReaderStyle& style) {
    if (databaseFile.empty()) return;

    sqlite3* databaseHandle = nullptr;
    int status = sqlite3_open_v2(databaseFile.c_str(), &databaseHandle, SQLITE_OPEN_READONLY, nullptr);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> database(databaseHandle, sqlite3_close);
    if (status != SQLITE_OK) return;

    // NickelMenu passes the selection only. The most recently read top-level book is a heuristic.
    constexpr char query[] = R"sql(
        SELECT settings.ReadingFontFamily, settings.ReadingFontSize
        FROM content_settings AS settings
        WHERE settings.ContentType = 6 AND settings.ContentID = (
            SELECT ContentID FROM content
            WHERE BookID IS NULL AND ContentType = 6 AND datetime(DateLastRead) IS NOT NULL
            ORDER BY datetime(DateLastRead) DESC, ContentID LIMIT 1
        )
        ORDER BY settings.DateModified DESC LIMIT 1
    )sql";
    sqlite3_stmt* statementHandle = nullptr;
    status = sqlite3_prepare_v2(database.get(), query, -1, &statementHandle, nullptr);
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(statementHandle, sqlite3_finalize);
    if (status != SQLITE_OK || sqlite3_step(statement.get()) != SQLITE_ROW) return;

    const auto* family = sqlite3_column_text(statement.get(), 0);
    const int size = sqlite3_column_int(statement.get(), 1);
    if (family && *family) style.family = reinterpret_cast<const char*>(family);
    if (size > 0) style.fontSize = size;
}

}  // namespace

Settings Settings::load(const std::string& path) {
    const std::unique_ptr<json_object, decltype(&json_object_put)> root(json_object_from_file(path.c_str()),
                                                                    json_object_put);
    if (!root || !json_object_is_type(root.get(), json_type_object)) {
        throw std::runtime_error("Cannot read configuration: " + path);
    }

    auto* google = member(root.get(), "google", json_type_object);
    auto* reader = member(root.get(), "reader", json_type_object);
    auto* popup = member(root.get(), "popup", json_type_object);
    auto* input = member(root.get(), "input", json_type_object);
    json_object* multiplierSetting = nullptr;
    if (!json_object_object_get_ex(reader, "nickel_size_multiplier", &multiplierSetting) ||
        (!json_object_is_type(multiplierSetting, json_type_double) &&
         !json_object_is_type(multiplierSetting, json_type_int))) {
        throw std::runtime_error("Invalid configuration field: nickel_size_multiplier");
    }
    const double multiplier = json_object_get_double(multiplierSetting);
    if (!std::isfinite(multiplier) || multiplier < 0.1 || multiplier > 10.0) {
        throw std::runtime_error("nickel_size_multiplier is out of range");
    }

    Settings result{
        {stringSetting(google, "source_language"), stringSetting(google, "target_language"),
         stringSetting(google, "certificate_file"), integerSetting(google, "timeout_seconds", 1, 90),
         integerSetting(google, "maximum_input_bytes", 1, 24000)},
        {stringSetting(reader, "preferences_file"), stringSetting(reader, "database_file"),
         stringSetting(reader, "fallback_font_file"),
         arraySetting<std::string>(reader, "font_directories", json_type_string, json_object_get_string),
         integerSetting(reader, "fallback_font_pixels", 8, 120),
         integerSetting(reader, "minimum_font_pixels", 8, 120),
         integerSetting(reader, "maximum_font_pixels", 8, 120), multiplier},
        {integerSetting(popup, "reference_dpi", 72, 600), integerSetting(popup, "minimum_width_percent", 20, 98),
         integerSetting(popup, "maximum_width_percent", 20, 98),
         integerSetting(popup, "maximum_height_percent", 25, 98), integerSetting(popup, "padding", 4, 64),
         integerSetting(popup, "border", 1, 12), integerSetting(popup, "section_gap", 1, 64),
         integerSetting(popup, "scrollbar_width", 4, 64), integerSetting(popup, "minimum_thumb_height", 4, 120),
         integerSetting(popup, "swipe_threshold", 1, 80)},
        {stringSetting(input, "device_directory"), stringSetting(input, "touch_device"),
         arraySetting<int>(input, "reader_keys", json_type_int, [](json_object* value) {
             const auto code = json_object_get_int64(value);
             if (code < 0 || code > 767) throw std::runtime_error("Invalid Linux input key code");
             return static_cast<int>(code);
         })}
    };
    if (result.google.targetLanguage.empty() || result.reader.minimumFontPixels > result.reader.maximumFontPixels ||
        result.popup.minimumWidthPercent > result.popup.maximumWidthPercent) {
        throw std::runtime_error("Invalid language or configuration range");
    }
    return result;
}

ReaderStyle NickelPreferences::read() const {
    ReaderStyle style{"", 0, false};
    std::ifstream preferences(settings_.preferencesFile);
    std::string line;
    bool inReadingSection = false;
    while (std::getline(preferences, line)) {
        auto entry = trim(line);
        if (!entry.empty() && entry.front() == '[') {
            inReadingSection = entry == "[Reading]";
        } else if (inReadingSection) {
            const auto separator = entry.find('=');
            if (separator == std::string_view::npos) continue;
            const auto key = trim(entry.substr(0, separator));
            const auto value = trim(entry.substr(separator + 1));
            if (key == "readingFontFamily") {
                style.family = value.size() >= 2 && value.front() == '"' && value.back() == '"'
                    ? value.substr(1, value.size() - 2) : value;
            } else if (key == "readingFontSize") {
                style.fontSize = positiveInteger(value);
            } else if (key == "DarkMode") {
                style.darkMode = value == "true" || value == "1";
            }
        }
    }
    readBookStyle(settings_.databaseFile, style);
    return style;
}
