// Tessera Studio - what a person sees of a block: its name in their language and its group.
#pragma once

#include "StudioText.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace tessera::studio {

class BlockNames {
public:
    // Reads the game's language file (data/resource_packs/vanilla/texts/<code>.lang).
    void        load(std::filesystem::path const& vanillaPack, Lang lang);
    std::string name(std::string const& javaBlock) const; // the id in words when the game has no name
    bool        loaded() const { return !mLang.empty(); }
    std::vector<std::string> items() const; // the game's item ids that have a name (item.<id>.name)
    std::string text(std::string const& key) const; // a line of the language file ("enchantment.damage.all"), "" if none

private:
    std::map<std::string, std::string> mLang;
};

enum class Category { Redstone, Functional, Colored, Glass, Plants, Minerals, Wood, Natural, Building, Other, Count };
Category    categoryOf(std::string const& javaBlock);
char const* categoryName(Category c);

} // namespace tessera::studio
