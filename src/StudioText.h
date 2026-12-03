// Tessera Studio - words in the three languages (繁體中文 / 简体中文 / English); see StudioStrings.inc.
#pragma once

#include <filesystem>
#include <format>
#include <string>
#include <vector>

namespace tessera::studio {

enum class Lang { Hant, Hans, En };

struct Texts {
#define X(id, hant, hans, en) char const* id;
#include "StudioStrings.inc"
#undef X
};

Texts const&             T();
Texts const&             textsFor(Lang lang);
Lang                     language();
void                     setLanguage(Lang lang);
Lang                     systemLanguage();
std::vector<std::string> allTexts();

// A translated format string with arguments.
template <class... Args>
std::string tr(char const* format, Args... args) {
    return std::vformat(format, std::make_format_args(args...));
}

std::filesystem::path dataDir(); // %LOCALAPPDATA%\TesseraStudio

} // namespace tessera::studio
