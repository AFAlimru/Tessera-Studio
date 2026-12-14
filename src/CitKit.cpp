#include "CitKit.h"

#include <algorithm>
#include <climits>
#include <format>
#include <set>
#include <sstream>

namespace tessera::studio::citkit {

std::vector<RuleFile> loadRules(java::Assets const& pack) {
    std::set<std::string> paths; // sorted, as the game lists them
    for (char const* dir : {"assets/minecraft/optifine/cit/", "assets/minecraft/mcpatcher/cit/"})
        for (auto const& p : pack.list(dir))
            if (p.ends_with(".properties")) paths.insert(p);
    std::vector<RuleFile> out;
    for (auto const& path : paths) {
        RuleFile f;
        f.path = path;
        if (auto t = pack.read(path)) f.text = *t;
        f.rule = cit::parse(path, f.text, f.error);
        out.push_back(std::move(f));
    }
    std::stable_sort(out.begin(), out.end(), [](RuleFile const& a, RuleFile const& b) {
        return (a.rule ? a.rule->weight : 0) > (b.rule ? b.rule->weight : 0);
    });
    return out;
}

std::string shortName(std::string const& path) {
    for (char const* dir : {"assets/minecraft/optifine/cit/", "assets/minecraft/mcpatcher/cit/"})
        if (path.starts_with(dir)) return path.substr(std::string(dir).size());
    return path;
}

std::string iconName(cit::Rule const& r) {
    if (!r.model.empty() || r.texture.empty()) return {};
    std::string p = r.texture;
    if (p.ends_with(".png")) p.resize(p.size() - 4);
    if (p.starts_with("assets/minecraft/optifine/") || p.starts_with("assets/minecraft/mcpatcher/")) return p.substr(17);
    if (p.starts_with("assets/minecraft/textures/")) return p.substr(26);
    return p;
}

namespace {

struct Wear {
    char const* id;
    int         max;
};
// Java's durability of the items that wear.
constexpr Wear kWear[] = {
    {"wooden_sword", 59}, {"wooden_shovel", 59}, {"wooden_pickaxe", 59}, {"wooden_axe", 59}, {"wooden_hoe", 59},
    {"stone_sword", 131}, {"stone_shovel", 131}, {"stone_pickaxe", 131}, {"stone_axe", 131}, {"stone_hoe", 131},
    {"copper_sword", 190}, {"copper_shovel", 190}, {"copper_pickaxe", 190}, {"copper_axe", 190}, {"copper_hoe", 190},
    {"iron_sword", 250}, {"iron_shovel", 250}, {"iron_pickaxe", 250}, {"iron_axe", 250}, {"iron_hoe", 250},
    {"golden_sword", 32}, {"golden_shovel", 32}, {"golden_pickaxe", 32}, {"golden_axe", 32}, {"golden_hoe", 32},
    {"diamond_sword", 1561}, {"diamond_shovel", 1561}, {"diamond_pickaxe", 1561}, {"diamond_axe", 1561}, {"diamond_hoe", 1561},
    {"netherite_sword", 2031}, {"netherite_shovel", 2031}, {"netherite_pickaxe", 2031}, {"netherite_axe", 2031}, {"netherite_hoe", 2031},
    {"leather_helmet", 55}, {"leather_chestplate", 80}, {"leather_leggings", 75}, {"leather_boots", 65},
    {"chainmail_helmet", 165}, {"chainmail_chestplate", 240}, {"chainmail_leggings", 225}, {"chainmail_boots", 195},
    {"copper_helmet", 121}, {"copper_chestplate", 176}, {"copper_leggings", 165}, {"copper_boots", 143},
    {"iron_helmet", 165}, {"iron_chestplate", 240}, {"iron_leggings", 225}, {"iron_boots", 195},
    {"golden_helmet", 77}, {"golden_chestplate", 112}, {"golden_leggings", 105}, {"golden_boots", 91},
    {"diamond_helmet", 363}, {"diamond_chestplate", 528}, {"diamond_leggings", 495}, {"diamond_boots", 429},
    {"netherite_helmet", 407}, {"netherite_chestplate", 592}, {"netherite_leggings", 555}, {"netherite_boots", 481},
    {"turtle_helmet", 275}, {"elytra", 432}, {"shield", 336}, {"bow", 384}, {"crossbow", 465}, {"trident", 250},
    {"mace", 500}, {"fishing_rod", 64}, {"shears", 238}, {"flint_and_steel", 64}, {"carrot_on_a_stick", 25},
    {"warped_fungus_on_a_stick", 100}, {"brush", 64}, {"wolf_armor", 64},
};

struct Enchant {
    char const* id;
    char const* key; // the game's language key, after "enchantment."
};
// Java's ids, in Bedrock's Enchant::Type order (as Tessera's game layer has them).
constexpr Enchant kEnchants[] = {
    {"protection", "protect.all"}, {"fire_protection", "protect.fire"}, {"feather_falling", "protect.fall"},
    {"blast_protection", "protect.explosion"}, {"projectile_protection", "protect.projectile"}, {"thorns", "thorns"},
    {"respiration", "oxygen"}, {"depth_strider", "waterWalker"}, {"aqua_affinity", "waterWorker"}, {"sharpness", "damage.all"},
    {"smite", "damage.undead"}, {"bane_of_arthropods", "damage.arthropods"}, {"knockback", "knockback"}, {"fire_aspect", "fire"},
    {"looting", "lootBonus"}, {"efficiency", "digging"}, {"silk_touch", "untouching"}, {"unbreaking", "durability"},
    {"fortune", "lootBonusDigger"}, {"power", "arrowDamage"}, {"punch", "arrowKnockback"}, {"flame", "arrowFire"},
    {"infinity", "arrowInfinite"}, {"luck_of_the_sea", "lootBonusFishing"}, {"lure", "fishingSpeed"}, {"frost_walker", "frostwalker"},
    {"mending", "mending"}, {"binding_curse", "curse.binding"}, {"vanishing_curse", "curse.vanishing"}, {"impaling", "tridentImpaling"},
    {"riptide", "tridentRiptide"}, {"loyalty", "tridentLoyalty"}, {"channeling", "tridentChanneling"}, {"multishot", "crossbowMultishot"},
    {"piercing", "crossbowPiercing"}, {"quick_charge", "crossbowQuickCharge"}, {"soul_speed", "soul_speed"}, {"swift_sneak", "swift_sneak"},
    {"wind_burst", "heavy_weapon.windburst"}, {"density", "heavy_weapon.density"}, {"breach", "heavy_weapon.breach"}, {"lunge", "lunge"},
};

constexpr char const* kPotions[] = {
    "water", "mundane", "thick", "awkward", "night_vision", "long_night_vision", "invisibility", "long_invisibility",
    "leaping", "long_leaping", "strong_leaping", "fire_resistance", "long_fire_resistance", "swiftness", "long_swiftness",
    "strong_swiftness", "slowness", "long_slowness", "strong_slowness", "water_breathing", "long_water_breathing", "healing",
    "strong_healing", "harming", "strong_harming", "poison", "long_poison", "strong_poison", "regeneration",
    "long_regeneration", "strong_regeneration", "strength", "long_strength", "strong_strength", "weakness", "long_weakness",
    "luck", "turtle_master", "long_turtle_master", "strong_turtle_master", "slow_falling", "long_slow_falling",
    "wind_charged", "weaving", "oozing", "infested",
};

std::string rangesText(std::vector<cit::Range> const& rs) {
    std::string out;
    for (auto const& r : rs) {
        std::string const pc = r.percent ? "%" : "";
        std::string       one;
        if (r.lo == r.hi) one = std::to_string(r.lo) + pc;
        else if (r.lo == LONG_MIN) one = "-" + std::to_string(r.hi) + pc;
        else if (r.hi == LONG_MAX) one = std::to_string(r.lo) + pc + "-";
        else one = std::to_string(r.lo) + pc + "-" + std::to_string(r.hi) + pc;
        out += (out.empty() ? "" : " ") + one;
    }
    return out;
}

std::string joined(std::vector<std::string> const& v) {
    std::string out;
    for (auto const& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

// A key as the parser reads it: no escapes, no "minecraft:".
std::string plainKey(std::string k) {
    std::string out;
    for (char c : k)
        if (c != '\\') out += c;
    if (auto at = out.find("minecraft:"); at != std::string::npos) out.erase(at, 10);
    return out;
}

struct Line {
    std::string raw, value; // the key as written, its value
};
std::map<std::string, Line> keysOf(std::string const& text) {
    std::map<std::string, Line> out;
    std::istringstream          in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto const s = line.find_first_not_of(" \t");
        if (s == std::string::npos || line[s] == '#' || line[s] == '!') continue;
        auto const eq = line.find('=', s);
        if (eq == std::string::npos) continue;
        std::string k = line.substr(s, eq - s), v = line.substr(eq + 1);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        auto const vs = v.find_first_not_of(" \t");
        v             = vs == std::string::npos ? "" : v.substr(vs);
        while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
        out[plainKey(k)] = {k, v};
    }
    return out;
}

// The keys each field may be written under; the first is used for a new line.
struct Field {
    std::vector<std::string> keys;
    std::string              value;
};

} // namespace

int maxDamage(std::string const& item) {
    for (auto const& w : kWear)
        if (item == w.id) return w.max;
    return 0;
}

std::vector<std::string> const& wearingItems() {
    static std::vector<std::string> const v = [] {
        std::vector<std::string> o;
        for (auto const& w : kWear) o.push_back(w.id);
        return o;
    }();
    return v;
}

std::vector<std::string> const& enchantments() {
    static std::vector<std::string> const v = [] {
        std::vector<std::string> o;
        for (auto const& e : kEnchants) o.push_back(e.id);
        return o;
    }();
    return v;
}

std::string enchantmentKey(std::string const& id) {
    for (auto const& e : kEnchants)
        if (id == e.id) return std::string("enchantment.") + e.key;
    return {};
}

std::vector<std::string> const& potions() {
    static std::vector<std::string> const v(std::begin(kPotions), std::end(kPotions));
    return v;
}

cit::Facts factsOf(Stack const& s) {
    cit::Facts f;
    f.id        = s.id;
    f.maxDamage = maxDamage(s.id);
    f.damage    = std::clamp<long>(s.damage, 0, std::max(0L, f.maxDamage));
    f.count     = std::max(1, s.count);
    if (s.named) f.name = s.name;
    auto const enchants = s.enchants;
    f.enchantLevel      = [enchants](std::string const& id) {
        auto it = enchants.find(id);
        return it == enchants.end() ? 0 : it->second;
    };
    if (!s.potion.empty()) {
        std::string const p = s.potion;
        f.potion            = [p]() -> std::optional<std::string> { return p; };
    }
    return f;
}

std::vector<Check> explain(cit::Rule const& r, Stack const& s) {
    cit::Facts const   f = factsOf(s);
    std::vector<Check> out;
    // Each condition alone, checked by Tessera's own matcher.
    auto alone = [&](auto&& keep) {
        cit::Rule one;
        one.items = {f.id};
        keep(one);
        return cit::matches(one, f);
    };
    out.push_back({Check::What::Item, std::find(r.items.begin(), r.items.end(), f.id) != r.items.end(), joined(r.items)});
    if (r.name) {
        std::string want = r.name->text;
        if (r.name->kind == cit::NameMatch::Kind::Pattern) want = "pattern: " + want;
        if (r.name->kind == cit::NameMatch::Kind::Regex) want = "regex: " + want;
        out.push_back({Check::What::Name, alone([&](cit::Rule& o) { o.name = r.name; }), want});
    }
    if (!r.damage.empty()) out.push_back({Check::What::Damage, alone([&](cit::Rule& o) { o.damage = r.damage; }), rangesText(r.damage)});
    if (!r.stackSize.empty())
        out.push_back({Check::What::Count, alone([&](cit::Rule& o) { o.stackSize = r.stackSize; }), rangesText(r.stackSize)});
    if (!r.enchantmentIds.empty() || !r.enchantmentLevels.empty()) {
        std::string want = joined(r.enchantmentIds);
        if (!r.enchantmentLevels.empty()) want += " Lv " + rangesText(r.enchantmentLevels);
        out.push_back({Check::What::Enchant, alone([&](cit::Rule& o) {
                           o.enchantmentIds    = r.enchantmentIds;
                           o.enchantmentLevels = r.enchantmentLevels;
                       }),
                       want});
    }
    if (!r.potions.empty()) out.push_back({Check::What::Potion, alone([&](cit::Rule& o) { o.potions = r.potions; }), joined(r.potions)});
    return out;
}

bool heldLikeTool(std::string const& item) {
    for (char const* k : {"_sword", "_pickaxe", "_axe", "_shovel", "_hoe", "mace", "trident", "fishing_rod", "carrot_on_a_stick",
                          "warped_fungus_on_a_stick", "stick", "blaze_rod", "breeze_rod", "bone"})
        if (item.ends_with(k)) return true;
    return false;
}

std::string handDisplay(bool held) {
    std::string const hand = held ? R"("thirdperson_righthand": {"rotation": [0, -90, 55], "translation": [0, 4, 0.5], "scale": [0.85, 0.85, 0.85]},
  "thirdperson_lefthand": {"rotation": [0, 90, -55], "translation": [0, 4, 0.5], "scale": [0.85, 0.85, 0.85]},)"
                                  : R"("thirdperson_righthand": {"translation": [0, 3, 1], "scale": [0.55, 0.55, 0.55]},
  "thirdperson_lefthand": {"translation": [0, 3, 1], "scale": [0.55, 0.55, 0.55]},)";
    return "{" + hand + R"(
  "firstperson_righthand": {"rotation": [0, -90, 25], "translation": [1.13, 3.2, 1.13], "scale": [0.68, 0.68, 0.68]},
  "firstperson_lefthand": {"rotation": [0, 90, -25], "translation": [1.13, 3.2, 1.13], "scale": [0.68, 0.68, 0.68]},
  "gui": {"rotation": [0, 0, 0], "translation": [0, 0, 0], "scale": [1, 1, 1]},
  "ground": {"translation": [0, 2, 0], "scale": [0.5, 0.5, 0.5]},
  "head": {"rotation": [0, 180, 0], "translation": [0, 13, 7]},
  "fixed": {"rotation": [0, 180, 0]}})";
}

Form formOf(std::string const& text) {
    auto const k = keysOf(text);
    auto       v = [&](std::initializer_list<char const*> keys) {
        for (char const* key : keys)
            if (auto it = k.find(key); it != k.end()) return it->second.value;
        return std::string{};
    };
    Form f;
    f.items         = v({"items", "matchItems"});
    f.texture       = v({"texture"});
    f.model         = v({"model"});
    f.damage        = v({"damage"});
    f.stackSize     = v({"stackSize"});
    f.enchantIds    = v({"enchantmentIDs", "enchantments"});
    f.enchantLevels = v({"enchantmentLevels"});
    f.potions       = v({"nbt.Potion", "components.potion_contents.potion", "components.potion_contents"});
    f.weight        = std::atoi(v({"weight"}).c_str());
    std::string name = v({"nbt.display.Name", "components.custom_name"});
    if (!name.empty()) {
        f.nameKind = 1;
        auto prefix = [&](std::string_view p, int kind, bool ic) {
            if (!name.starts_with(p)) return false;
            name = name.substr(p.size()), f.nameKind = kind, f.nameIgnoreCase = ic;
            return true;
        };
        prefix("pattern:", 2, false) || prefix("ipattern:", 2, true) || prefix("regex:", 3, false) || prefix("iregex:", 3, true);
        f.name = name;
    }
    return f;
}

std::string writeForm(Form const& f, std::string const& oldText) {
    std::string name;
    if (f.nameKind == 1) name = f.name;
    else if (f.nameKind == 2) name = (f.nameIgnoreCase ? "ipattern:" : "pattern:") + f.name;
    else if (f.nameKind == 3) name = (f.nameIgnoreCase ? "iregex:" : "regex:") + f.name;
    std::vector<Field> want = {
        {{"items", "matchItems"}, f.items},
        {{"texture"}, f.texture},
        {{"model"}, f.model},
        {{"damage"}, f.damage},
        {{"stackSize"}, f.stackSize},
        {{"enchantmentIDs", "enchantments"}, f.enchantIds},
        {{"enchantmentLevels"}, f.enchantLevels},
        {{"nbt.display.Name", "components.custom_name"}, name},
        {{"nbt.Potion", "components.potion_contents.potion", "components.potion_contents"}, f.potions},
        {{"weight"}, f.weight ? std::to_string(f.weight) : ""},
    };
    std::vector<bool>  done(want.size());
    std::string        out;
    std::istringstream in(oldText);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto const s  = line.find_first_not_of(" \t");
        auto const eq = s == std::string::npos ? std::string::npos : line.find('=', s);
        if (s != std::string::npos && line[s] != '#' && line[s] != '!' && eq != std::string::npos) {
            std::string k = line.substr(s, eq - s);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
            std::string const pk = plainKey(k);
            auto it = std::find_if(want.begin(), want.end(), [&](Field const& w) { return std::find(w.keys.begin(), w.keys.end(), pk) != w.keys.end(); });
            if (it != want.end()) {
                size_t const i = size_t(it - want.begin());
                if (!done[i] && !it->value.empty()) out += k + "=" + it->value + "\n";
                done[i] = true;
                continue;
            }
        }
        out += line + "\n";
    }
    for (size_t i = 0; i < want.size(); ++i)
        if (!done[i] && !want[i].value.empty()) out += want[i].keys[0] + "=" + want[i].value + "\n";
    return out;
}

} // namespace tessera::studio::citkit
