#include "CitKit.h"

#include "RuleLines.h"

#include <algorithm>
#include <array>
#include <cctype>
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
        f.rule = cit::parse(path, f.text, f.error, [&](std::string const& p) { return pack.read(p).has_value(); });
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
std::string plainKey(std::string const& k) {
    std::string out = cit::unescape(k);
    if (auto at = out.find("minecraft:"); at != std::string::npos) out.erase(at, 10);
    return out;
}

// What unescape() takes back. Other scripts stay as they are (these files are read as UTF-8).
std::string escaped(std::string const& v) {
    std::string out;
    for (char c : v) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == ' ' && out.empty()) out += "\\ ";
        else out += c;
    }
    return out;
}

std::vector<RuleLine> linesOf(std::string const& text) { return ruleLines(text, "=: \t", ""); }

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
    if (!r.damage.empty()) out.push_back({Check::What::Damage, alone([&](cit::Rule& o) { o.damage = r.damage, o.damageMask = r.damageMask; }), rangesText(r.damage)});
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
    if (r.hand != cit::Hand::Any) out.push_back({Check::What::Hand, r.hand == cit::Hand::Main, r.hand == cit::Hand::Off ? "off" : "main", r.hand == cit::Hand::Main}); // (a slot counts as the main hand)
    for (auto const& c : r.conditions) { // lore, trims, fireworks...: the test stack has wear, a name, enchantments and a potion only
        static std::set<std::string> const kTold = {"custom_name", "damage", "max_damage", "enchantments", "stored_enchantments", "potion_contents"};
        std::string const&                 v     = c.value.text;
        out.push_back({Check::What::Other, alone([&](cit::Rule& o) { o.conditions = {c}; }),
                       c.path + (c.value.kind == cit::ValueMatch::Kind::Exists ? (c.value.exists ? " exists" : " exists:false") : (c.value.negate ? "=!" : "=") + v),
                       kTold.contains(c.path.substr(0, c.path.find('.')))});
    }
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

namespace {

// The keys a field may be written under; the first is used for a new line.
constexpr int kFields = 10;
std::array<std::vector<std::string>, kFields> const& fieldKeys() {
    static std::array<std::vector<std::string>, kFields> const keys = {{
        {"items", "matchItems"},
        {"texture"},
        {"model"},
        {"damage"},
        {"stackSize", "stack_size", "amount"},
        {"enchantmentIDs", "enchantments"},
        {"enchantmentLevels", "enchantment_levels"},
        {"nbt.display.Name", "components.custom_name"},
        {"nbt.Potion", "components.potion_contents.potion", "components.potion_contents"},
        {"weight", "cit_weight", "citWeight"},
    }};
    return keys;
}

std::array<std::string, kFields> valuesOf(Form const& f) {
    std::string name;
    if (f.nameKind == 1) name = f.name;
    else if (f.nameKind == 2) name = (f.nameIgnoreCase ? "ipattern:" : "pattern:") + f.name;
    else if (f.nameKind == 3) name = (f.nameIgnoreCase ? "iregex:" : "regex:") + f.name;
    return {f.items, f.texture, f.model, f.damage, f.stackSize, f.enchantIds, f.enchantLevels, name, f.potions, f.weight ? std::to_string(f.weight) : ""};
}

} // namespace

Form formOf(std::string const& text) {
    std::map<std::string, std::string> k;
    for (auto const& l : linesOf(text))
        if (!l.key.empty()) k[plainKey(l.key)] = cit::unescape(l.value);
    auto v = [&](size_t field) {
        for (auto const& key : fieldKeys()[field])
            if (auto it = k.find(key); it != k.end() && !it->second.empty()) return it->second;
        return std::string{};
    };
    Form f;
    f.items         = v(0);
    f.texture       = v(1);
    f.model         = v(2);
    f.damage        = v(3);
    f.stackSize     = v(4);
    f.enchantIds    = v(5);
    f.enchantLevels = v(6);
    f.potions       = v(8);
    f.weight        = std::atoi(v(9).c_str());
    std::string name = v(7);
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
    auto const                want = valuesOf(f), had = valuesOf(formOf(oldText));
    std::array<bool, kFields> done{};
    std::vector<RuleLine>     lines = linesOf(oldText);
    bool const                crlf  = oldText.find("\r\n") != std::string::npos;
    for (auto& l : lines) {
        if (l.key.empty()) continue;
        std::string const pk = plainKey(l.key);
        for (size_t i = 0; i < kFields; ++i) {
            auto const& keys = fieldKeys()[i];
            if (want[i] == had[i] || std::find(keys.begin(), keys.end(), pk) == keys.end()) continue;
            l.raw = done[i] || want[i].empty() ? std::string{} : l.key + "=" + escaped(want[i]) + (crlf ? "\r\n" : "\n");
            done[i] = true;
        }
    }
    std::vector<std::string> add;
    for (size_t i = 0; i < kFields; ++i)
        if (want[i] != had[i] && !done[i] && !want[i].empty()) add.push_back(fieldKeys()[i][0] + "=" + escaped(want[i]));
    return joinLines(lines, add, crlf);
}

std::string lostBackslash(std::string const& text) {
    for (auto const& l : linesOf(text)) {
        std::string const& v = l.value;
        if (v.find("regex:") > 8) continue; // ("regex:", "iregex:", "!raw:regex:")
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i] == '\\') {
                if (i + 1 < v.size() && std::isalpha(static_cast<unsigned char>(v[i + 1])) && v[i + 1] != 'u') return v;
                ++i;
            }
    }
    return {};
}

} // namespace tessera::studio::citkit
