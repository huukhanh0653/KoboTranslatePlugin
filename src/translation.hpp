#pragma once

#include "settings.hpp"

#include <atomic>
#include <string>
#include <string_view>

struct Translation {
    std::string text;
    std::string sourceLanguage;
};

class GoogleTranslator {
public:
    explicit GoogleTranslator(const Settings::Google& settings) : settings_(settings) {}

    Translation translate(const std::string& source, const std::atomic_bool& cancelled) const;
    static Translation decodeResponse(std::string_view response, long httpStatus = 200);

private:
    const Settings::Google& settings_;
};
