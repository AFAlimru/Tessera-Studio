#include "BlockInfo.h"

#include "JavaModel.h"

#include <fstream>
#include <initializer_list>

namespace tessera::studio {

void BlockNames::load(std::filesystem::path const& vanillaPack, Lang lang) {
    mLang.clear();
    char const*   code = lang == Lang::Hant ? "zh_TW.lang" : lang == Lang::Hans ? "zh_CN.lang" : "en_US.lang";
    std::ifstream in(vanillaPack / "texts" / code, std::ios::binary);
    std::string   line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (!line.starts_with("tile.") && !line.starts_with("item.") && !line.starts_with("enchantment.")) continue;
        auto const eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string v = line.substr(eq + 1);
        if (auto tab = v.find('\t'); tab != std::string::npos) v.resize(tab);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
        mLang.emplace(line.substr(0, eq), v);
    }
}

std::vector<std::string> BlockNames::items() const {
    std::vector<std::string> out;
    for (auto const& [k, v] : mLang) {
        if (!k.starts_with("item.") || !k.ends_with(".name")) continue;
        std::string const id = k.substr(5, k.size() - 10);
        if (id.empty() || id.find('.') != std::string::npos) continue;
        bool plain = true;
        for (char c : id) plain &= (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (plain) out.push_back(id);
    }
    return out;
}

std::string BlockNames::text(std::string const& key) const {
    auto it = mLang.find(key);
    return it == mLang.end() ? std::string{} : it->second;
}

std::string BlockNames::name(std::string const& javaBlock) const {
    auto find = [&](std::string const& k) -> std::string const* {
        auto it = mLang.find(k);
        return it == mLang.end() ? nullptr : &it->second;
    };
    static std::map<std::string, std::string> const alias = {{"light_gray", "silver"}, {"dark_oak", "big_oak"}};
    for (std::string const& n : {bedrockNameOf(javaBlock), javaBlock}) {
        for (std::string const& k : {"tile." + n + ".name", "item." + n + ".name"})
            if (auto v = find(k)) return *v;
        // Older names: "tile.<kind>.<variant>.name" (tile.log.oak.name, tile.wool.black.name...).
        for (size_t cut = n.find('_'); cut != std::string::npos; cut = n.find('_', cut + 1)) {
            std::string a = n.substr(0, cut), b = n.substr(cut + 1);
            if (auto al = alias.find(a); al != alias.end()) a = al->second;
            for (std::string const& k : {"tile." + b + "." + a + ".name", "tile." + a + "." + b + ".name"})
                if (auto v = find(k)) return *v;
        }
    }
    // The id in words: "oak_log" -> "Oak Log".
    std::string out;
    bool        up = true;
    for (char c : javaBlock) {
        if (c == '_') {
            out += ' ';
            up = true;
        } else {
            out += up ? char(std::toupper(uint8_t(c))) : c;
            up = false;
        }
    }
    return out;
}

Category categoryOf(std::string const& b) {
    auto has = [&](std::initializer_list<char const*> words) {
        for (char const* w : words)
            if (b.find(w) != std::string::npos) return true;
        return false;
    };
    if (has({"button", "pressure_plate", "lever", "redstone", "repeater", "comparator", "piston", "observer", "dispenser", "dropper", "hopper",
             "daylight_detector", "target", "tripwire", "note_block", "rail", "tnt", "lightning_rod", "sculk_sensor", "crafter", "trapped_chest",
             "lectern", "detector", "copper_bulb"}))
        return Category::Redstone;
    if (has({"crafting_table", "furnace", "smoker", "chest", "barrel", "anvil", "enchanting", "brewing", "cauldron", "composter", "beacon", "bell",
             "campfire", "grindstone", "loom", "smithing", "stonecutter", "cartography", "fletching", "lantern", "torch", "ladder", "scaffolding",
             "beehive", "bee_nest", "jukebox", "respawn_anchor", "lodestone", "conduit", "portal", "spawner", "vault", "decorated_pot", "flower_pot",
             "_head", "skull", "bed", "shelf", "sign"}))
        return Category::Functional;
    if (has({"glass"})) return Category::Glass;
    if (has({"wool", "carpet", "concrete", "terracotta", "banner", "candle", "shulker_box"})) return Category::Colored;
    if (has({"sapling", "dandelion", "poppy", "orchid", "allium", "bluet", "tulip", "daisy", "cornflower", "lily", "rose", "sunflower", "lilac",
             "peony", "petals", "blossom", "mushroom", "wheat", "carrots", "potatoes", "beetroots", "vine", "sugar_cane", "cactus", "bamboo", "kelp",
             "seagrass", "coral", "fern", "short_grass", "tall_grass", "bush", "roots", "fungus", "azalea", "dripleaf", "berry", "pitcher",
             "torchflower", "cocoa", "stem", "melon", "pumpkin", "nether_wart", "chorus", "hanging_moss", "pale_moss_carpet", "flower"}))
        return Category::Plants;
    if (has({"ore", "raw_", "iron", "gold", "diamond", "emerald", "lapis", "netherite", "copper", "amethyst", "coal_block", "quartz_block",
             "ancient_debris"}))
        return Category::Minerals;
    if (has({"planks", "_log", "_wood", "hyphae", "oak", "spruce", "birch", "jungle", "acacia", "mangrove", "cherry", "crimson", "warped",
             "bamboo"}))
        return Category::Wood;
    if (has({"dirt", "grass", "sand", "gravel", "clay", "snow", "ice", "leaves", "mud", "moss", "mycelium", "podzol", "netherrack", "end_stone",
             "soul", "magma", "obsidian", "sculk", "dripstone", "water", "lava", "bedrock", "farmland", "nylium", "wart_block", "shroomlight",
             "honeycomb", "sponge", "hay", "bone_block", "glowstone", "slime", "honey", "frogspawn", "froglight", "egg", "web"}))
        return Category::Natural;
    if (has({"stone", "brick", "cobble", "deepslate", "andesite", "diorite", "granite", "tuff", "blackstone", "basalt", "prismarine", "purpur",
             "quartz", "calcite", "_wall", "stairs", "slab", "pillar", "chiseled", "polished", "smooth", "cut_", "resin"}))
        return Category::Building;
    return Category::Other;
}

char const* categoryName(Category c) {
    auto& t = T();
    switch (c) {
    case Category::Redstone: return t.catRedstone;
    case Category::Functional: return t.catFunctional;
    case Category::Colored: return t.catColored;
    case Category::Glass: return t.catGlass;
    case Category::Plants: return t.catPlants;
    case Category::Minerals: return t.catMinerals;
    case Category::Wood: return t.catWood;
    case Category::Natural: return t.catNatural;
    case Category::Building: return t.catBuilding;
    default: return t.catOther;
    }
}

} // namespace tessera::studio
