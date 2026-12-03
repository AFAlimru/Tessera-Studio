#include "StudioText.h"

#include <Windows.h>

#include <string_view>

namespace tessera::studio {

namespace {

Texts const kHant{
#define X(id, hant, hans, en) hant,
#include "StudioStrings.inc"
#undef X
};
Texts const kHans{
#define X(id, hant, hans, en) hans,
#include "StudioStrings.inc"
#undef X
};
Texts const kEn{
#define X(id, hant, hans, en) en,
#include "StudioStrings.inc"
#undef X
};

Lang gLang = Lang::Hant;

} // namespace

Texts const& textsFor(Lang lang) { return lang == Lang::Hans ? kHans : lang == Lang::En ? kEn : kHant; }
Texts const& T() { return textsFor(gLang); }
Lang         language() { return gLang; }
void         setLanguage(Lang lang) { gLang = lang; }

Lang systemLanguage() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    if (!GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH)) return Lang::En;
    std::wstring_view const n(name);
    if (!n.starts_with(L"zh")) return Lang::En;
    if (n.find(L"TW") != n.npos || n.find(L"HK") != n.npos || n.find(L"MO") != n.npos || n.find(L"Hant") != n.npos) return Lang::Hant;
    return Lang::Hans;
}

std::vector<std::string> allTexts() {
    std::vector<std::string> out;
    for (Texts const* t : {&kHant, &kHans, &kEn}) {
        auto const* p = reinterpret_cast<char const* const*>(t);
        for (size_t i = 0; i < sizeof(Texts) / sizeof(char const*); ++i) out.emplace_back(p[i]);
    }
    return out;
}

} // namespace tessera::studio
