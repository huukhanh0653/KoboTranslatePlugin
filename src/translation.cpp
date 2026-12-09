#include "translation.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <curl/curl.h>
#include <json-c/json.h>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {

constexpr char translationUrl[] = "https://translation.googleapis.com/language/translate/v2";
constexpr size_t maximumResponseBytes = 1024 * 1024;

using JsonObject = std::unique_ptr<json_object, decltype(&json_object_put)>;

JsonObject parseJson(std::string_view response) {
    if (response.empty() || response.size() > maximumResponseBytes) return {nullptr, json_object_put};
    const std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(), json_tokener_free);
    if (!parser) throw std::bad_alloc();
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    JsonObject root(json_tokener_parse_ex(parser.get(), response.data(), static_cast<int>(response.size())),
                    json_object_put);
    if (json_tokener_get_error(parser.get()) != json_tokener_success) root.reset();
    return root;
}

void addString(json_object* parent, const char* key, const std::string& value) {
    auto* item = json_object_new_string_len(value.data(), static_cast<int>(value.size()));
    if (!item || json_object_object_add(parent, key, item) != 0) {
        if (item) json_object_put(item);
        throw std::bad_alloc();
    }
}

std::string readString(json_object* parent, const char* key) {
    json_object* value = nullptr;
    if (!json_object_object_get_ex(parent, key, &value) || !json_object_is_type(value, json_type_string)) return {};
    return {json_object_get_string(value), static_cast<size_t>(json_object_get_string_len(value))};
}

std::string googleErrorMessage(long status, json_object* root) {
    if (status == 403 || status == 429) {
        json_object* error = nullptr;
        json_object_object_get_ex(root, "error", &error);
        const auto message = readString(error, "message");
        bool dailyLimit = message.find("Daily Limit Exceeded") != std::string::npos;
        bool rateLimit = message.find("Rate Limit Exceeded") != std::string::npos;
        bool quota = status == 429 || readString(error, "status") == "RESOURCE_EXHAUSTED";

        json_object* errors = nullptr;
        if (json_object_object_get_ex(error, "errors", &errors) && json_object_is_type(errors, json_type_array)) {
            for (size_t index = 0; index < json_object_array_length(errors); ++index) {
                const auto reason = readString(json_object_array_get_idx(errors, index), "reason");
                dailyLimit = dailyLimit || reason == "dailyLimitExceeded";
                rateLimit = rateLimit || reason == "userRateLimitExceeded" || reason == "rateLimitExceeded";
                quota = quota || reason == "quotaExceeded";
            }
        }
        if (dailyLimit) return "Daily Google Translate quota reached. It resets at midnight Pacific Time.";
        if (rateLimit) return "Google Translate rate limit reached. Try again in a minute.";
        if (quota) return "Google Translate quota exceeded.";
    }
    if (status == 401 || status == 403) return "Google rejected the API key or project access.";
    return "Google Translate returned HTTP " + std::to_string(status);
}

size_t appendResponse(char* data, size_t size, size_t count, void* context) noexcept {
    auto& response = *static_cast<std::string*>(context);
    if (size != 0 && count > (maximumResponseBytes - response.size()) / size) return 0;
    try {
        response.append(data, size * count);
        return size * count;
    } catch (...) {
        return 0;
    }
}

int checkCancellation(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<const std::atomic_bool*>(context)->load() ? 1 : 0;
}

class CurlSession {
public:
    CurlSession() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw std::runtime_error("Could not start HTTPS");
        }
    }
    ~CurlSession() { curl_global_cleanup(); }
};

}  // namespace

Translation GoogleTranslator::decodeResponse(std::string_view response, long httpStatus) {
    const auto root = parseJson(response);
    if (httpStatus != 200) {
        throw std::runtime_error(googleErrorMessage(httpStatus, root.get()));
    }
    json_object* data = nullptr;
    json_object* translations = nullptr;
    if (!json_object_object_get_ex(root.get(), "data", &data) ||
        !json_object_object_get_ex(data, "translations", &translations) ||
        !json_object_is_type(translations, json_type_array) ||
        json_object_array_length(translations) != 1) {
        throw std::runtime_error("Invalid response from Google Translate");
    }
    auto* item = json_object_array_get_idx(translations, 0);

    // format=text requests plain text. The JSON parser decodes Unicode escapes and surrogate pairs.
    auto text = readString(item, "translatedText");
    if (text.empty()) throw std::runtime_error("Google Translate returned no text");
    return {std::move(text), readString(item, "detectedSourceLanguage")};
}

Translation GoogleTranslator::translate(const std::string& source, const std::atomic_bool& cancelled) const {
    if (source.size() > static_cast<size_t>(settings_.maximumInputBytes)) {
        throw std::runtime_error("Selected text is too long. Select a shorter passage.");
    }
    const char* key = std::getenv("KOBO_TRANSLATE_GOOGLE_API_KEY");
    if (!key || !*key) throw std::runtime_error("Google Translate API key is missing.");
    const std::string_view apiKey(key);
    if (!std::all_of(apiKey.begin(), apiKey.end(), [](unsigned char character) {
            return std::isalnum(character) || character == '-' || character == '_';
        })) {
        throw std::runtime_error("Google Translate API key contains invalid characters.");
    }
    static const CurlSession session;
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> request(curl_easy_init(), curl_easy_cleanup);
    if (!request) throw std::runtime_error("Could not create an HTTPS request");

    const JsonObject body(json_object_new_object(), json_object_put);
    if (!body) throw std::bad_alloc();
    addString(body.get(), "q", source);
    addString(body.get(), "target", settings_.targetLanguage);
    addString(body.get(), "format", "text");
    if (!settings_.sourceLanguage.empty() && settings_.sourceLanguage != "auto") {
        addString(body.get(), "source", settings_.sourceLanguage);
    }
    const char* payload = json_object_to_json_string_ext(body.get(), JSON_C_TO_STRING_PLAIN);
    if (!payload) throw std::bad_alloc();

    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr, "Content-Type: application/json; charset=utf-8"), curl_slist_free_all);
    if (!headers) throw std::bad_alloc();
    const std::string keyHeader = "X-Goog-Api-Key: " + std::string(apiKey);
    if (!curl_slist_append(headers.get(), keyHeader.c_str())) throw std::bad_alloc();

    std::string response;
    curl_easy_setopt(request.get(), CURLOPT_URL, translationUrl);
    curl_easy_setopt(request.get(), CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(request.get(), CURLOPT_POSTFIELDS, payload);
    curl_easy_setopt(request.get(), CURLOPT_WRITEFUNCTION, appendResponse);
    curl_easy_setopt(request.get(), CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(request.get(), CURLOPT_TIMEOUT, static_cast<long>(settings_.timeoutSeconds));
    curl_easy_setopt(request.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(request.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(request.get(), CURLOPT_XFERINFOFUNCTION, checkCancellation);
    curl_easy_setopt(request.get(), CURLOPT_XFERINFODATA, &cancelled);
    if (!settings_.certificateFile.empty()) {
        curl_easy_setopt(request.get(), CURLOPT_CAINFO, settings_.certificateFile.c_str());
    }

    const CURLcode result = curl_easy_perform(request.get());
    if (result != CURLE_OK) {
        throw std::runtime_error(std::string("Google Translate connection failed: ") + curl_easy_strerror(result));
    }
    long status = 0;
    curl_easy_getinfo(request.get(), CURLINFO_RESPONSE_CODE, &status);
    auto translation = decodeResponse(response, status);
    if (translation.sourceLanguage.empty() && settings_.sourceLanguage != "auto") {
        translation.sourceLanguage = settings_.sourceLanguage;
    }
    return translation;
}
