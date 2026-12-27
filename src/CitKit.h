// Tessera Studio - custom item icons (OptiFine CIT) for the 物品圖示 mode: the pack's rules in the
// order the game checks them, a stack to test them against, and the .properties file written back.
#pragma once

#include "PackKit.h"

#include "core/item/Cit.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio::citkit {

inline constexpr char const* kDir = "assets/minecraft/optifine/cit/";

// One .properties file of the pack.
struct RuleFile {
    std::string              path; // "assets/minecraft/optifine/cit/swords/excalibur.properties"
    std::string              text;
    std::optional<cit::Rule> rule; // null: it could not be read (error says why)
    std::string              error;
};
// optifine/cit and mcpatcher/cit, in the game's order: higher weight first, then by path.
std::vector<RuleFile> loadRules(java::Assets const& pack);
// The file's name under its folder ("swords/excalibur.properties").
std::string shortName(std::string const& path);

// The picture a rule shows, as the Studio names pictures ("optifine/cit/swords/excalibur", "item/x"),
// "" when it uses a model.
std::string iconName(cit::Rule const& r);

// The most damage an item takes (0: it does not wear).
int maxDamage(std::string const& item);
// Items that wear, for the wizard's lists.
std::vector<std::string> const& wearingItems();
// Java enchantment ids, and the game's language key of each ("enchantment.damage.all").
std::vector<std::string> const& enchantments();
std::string                     enchantmentKey(std::string const& id);
// Java potion ids.
std::vector<std::string> const& potions();

// A stack to test the rules with.
struct Stack {
    std::string                id = "diamond_sword";
    bool                       named = false;
    std::string                name;
    int                        damage = 0, count = 1;
    std::map<std::string, int> enchants; // id -> level
    std::string                potion;
};
cit::Facts factsOf(Stack const& s);

// What a rule asks of a stack, condition by condition.
struct Check {
    enum class What { Item, Name, Damage, Count, Enchant, Potion, Hand, Other } what;
    bool        ok = false;
    std::string want; // the condition in words ("50%-100%", "Excalibur")
    bool        known = true; // false: the test stack has nothing to say about it, only the game does
};
std::vector<Check> explain(cit::Rule const& r, Stack const& s);

// The "display" of Java's item/handheld (held) or item/generated, as JSON text, for a model made
// from a flat icon to be held as the flat item was.
std::string handDisplay(bool held);
// Items Java holds like tools (item/handheld).
bool heldLikeTool(std::string const& item);

// The settings form.
struct Form {
    std::string items, texture, model, damage, stackSize, enchantIds, enchantLevels, potions;
    int         nameKind = 0; // 0 any, 1 exact, 2 pattern (* ?), 3 regex
    bool        nameIgnoreCase = false;
    std::string name;
    int         weight = 0;
};
Form formOf(std::string const& text);
// The file with the form's values: only the lines whose value changed are rewritten (in place, under the key the
// file used), with the escapes .properties files need.
std::string writeForm(Form const& f, std::string const& oldText);
// A regular expression whose "\" the .properties format takes away ("regex:\d+" is read as "d+"), or "".
std::string lostBackslash(std::string const& text);

} // namespace tessera::studio::citkit
