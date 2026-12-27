// Vanilla blocks that are whole cubes but change with their state: turned ones (pistons, barrels,
// command blocks, glazed terracotta), columns (logs, pillars), fronts (furnaces, looms) and ones that
// swap a picture (lamps, bulbs, structure blocks). Which picture is on which side, how it is turned
// there and which way a state turns the block follow Java's blockstates.
#include "VanillaCubes.h"

#include <array>

namespace tessera::studio {

namespace {

struct Side {
    std::string tex;
    int         rot = 0; // quarter turns of the picture, in degrees
};
struct Look { // the block at x = 0, y = 0: its front to the north
    Side down, up, north, south, west, east;
    int  x = 0, y = 0;
};

int yOf(std::string const& facing) { return facing == "east" ? 90 : facing == "south" ? 180 : facing == "west" ? 270 : 0; }

} // namespace

std::optional<VanillaCube> vanillaCube(std::string const& block, State const& state, std::function<std::string(std::string const&)> const& tex) {
    std::string const b   = block.starts_with("waxed_") ? block.substr(6) : block;
    auto              get = [&](char const* k) {
        auto it = state.find(k);
        return it == state.end() ? std::string{} : it->second;
    };
    auto ends = [&](char const* s) { return b.ends_with(s); };
    auto on   = [&](char const* k) { return get(k) == "true"; };

    std::string const facing = get("facing"), axis = get("axis");
    Look              l;
    auto              all = [&](std::string const& t) { l.down = l.up = l.north = l.south = l.west = l.east = {t}; };
    // Six-way turns: a front on the north goes up with x 270 and down with x 90.
    auto turnFront = [&] { l.x = facing == "up" ? 270 : facing == "down" ? 90 : 0, l.y = l.x ? 0 : yOf(facing); };

    static std::map<std::string, std::array<std::string, 2>> const columns = { // side, end
        {"basalt", {"basalt_side", "basalt_top"}},
        {"polished_basalt", {"polished_basalt_side", "polished_basalt_top"}},
        {"bone_block", {"bone_block_side", "bone_block_top"}},
        {"hay_block", {"hay_block_side", "hay_block_top"}},
        {"purpur_pillar", {"purpur_pillar", "purpur_pillar_top"}},
        {"quartz_pillar", {"quartz_pillar", "quartz_pillar_top"}},
        {"deepslate", {"deepslate", "deepslate_top"}},
        {"infested_deepslate", {"deepslate", "deepslate_top"}},
        {"muddy_mangrove_roots", {"muddy_mangrove_roots_side", "muddy_mangrove_roots_top"}},
        {"ochre_froglight", {"ochre_froglight_side", "ochre_froglight_top"}},
        {"pearlescent_froglight", {"pearlescent_froglight_side", "pearlescent_froglight_top"}},
        {"verdant_froglight", {"verdant_froglight_side", "verdant_froglight_top"}},
    };
    struct Front {
        char const *front, *side, *top, *bottom, *lit; // lit: the front when lit or full of honey
    };
    static std::map<std::string, Front> const fronts = {
        {"furnace", {"furnace_front", "furnace_side", "furnace_top", "furnace_top", "furnace_front_on"}},
        {"blast_furnace", {"blast_furnace_front", "blast_furnace_side", "blast_furnace_top", "blast_furnace_top", "blast_furnace_front_on"}},
        {"smoker", {"smoker_front", "smoker_side", "smoker_top", "smoker_bottom", "smoker_front_on"}},
        {"loom", {"loom_front", "loom_side", "loom_top", "loom_bottom", nullptr}},
        {"carved_pumpkin", {"carved_pumpkin", "pumpkin_side", "pumpkin_top", "pumpkin_top", nullptr}},
        {"jack_o_lantern", {"jack_o_lantern", "pumpkin_side", "pumpkin_top", "pumpkin_top", nullptr}},
        {"beehive", {"beehive_front", "beehive_side", "beehive_end", "beehive_end", "beehive_front_honey"}},
        {"bee_nest", {"bee_nest_front", "bee_nest_side", "bee_nest_top", "bee_nest_bottom", "bee_nest_front_honey"}},
    };

    if (!axis.empty() && (columns.contains(b) || ends("_log") || ends("_wood") || ends("_stem") || ends("_hyphae") || ends("bamboo_block") || b == "creaking_heart")) {
        std::string side = b, end = b + "_top";
        if (auto it = columns.find(b); it != columns.end()) side = it->second[0], end = it->second[1];
        else if (ends("_wood")) side = end = b.substr(0, b.size() - 4) + "log";
        else if (ends("_hyphae")) side = end = b.substr(0, b.size() - 6) + "stem";
        else if (b == "creaking_heart") {
            std::string const s = get("creaking_heart_state");
            if (s == "awake" || s == "dormant") side = b + "_" + s, end = b + "_top_" + s;
        }
        all(side);
        if (ends("bamboo_block") || ends("cherry_log")) { // the pictures stay as they are, the ends move
            if (axis == "x") {
                l.down.rot = l.up.rot = l.north.rot = l.south.rot = 90;
                l.west = l.east = {end};
            } else if (axis == "z") {
                l.west.rot = l.east.rot = 90;
                l.north = l.south = {end};
            } else l.down = l.up = {end};
        } else {
            l.down = l.up = {end};
            if (axis == "x") l.x = 90, l.y = 90;
            else if (axis == "z") l.x = 90;
            bool const plain = b.find("basalt") != b.npos || b.find("deepslate") != b.npos || b == "bone_block" || b == "muddy_mangrove_roots" ||
                               ends("_wood") || ends("_stem") || ends("_hyphae");
            if (l.x && !plain) l.up.rot = 180;
        }
    } else if (auto f = fronts.find(b); f != fronts.end() && !facing.empty()) {
        auto const& t = f->second;
        all(t.side);
        l.up = {t.top}, l.down = {t.bottom};
        l.north = {t.lit && (on("lit") || get("honey_level") == "5") ? t.lit : t.front};
        l.y     = yOf(facing);
    } else if (b == "dispenser" || b == "dropper") {
        if (facing == "up" || facing == "down") all("furnace_top"), l.up = {b + "_front_vertical"}, l.x = facing == "down" ? 180 : 0;
        else all("furnace_side"), l.up = l.down = {"furnace_top"}, l.north = {b + "_front"}, l.y = yOf(facing);
    } else if (b == "barrel") {
        all("barrel_side");
        l.up = {on("open") ? "barrel_top_open" : "barrel_top"}, l.down = {"barrel_bottom"};
        l.x = facing == "down" ? 180 : facing == "up" || facing.empty() ? 0 : 90, l.y = l.x == 90 ? yOf(facing) : 0;
    } else if (b == "piston" || b == "sticky_piston") {
        l = {{"piston_side", 180}, {"piston_side"}, {b == "piston" ? "piston_top" : "piston_top_sticky"}, {"piston_bottom"}, {"piston_side", 270}, {"piston_side", 90}};
        turnFront();
    } else if (b == "observer") {
        l = {{"observer_top"}, {"observer_top"}, {"observer_front"}, {on("powered") ? "observer_back_on" : "observer_back"}, {"observer_side"}, {"observer_side"}};
        turnFront();
    } else if (b == "command_block" || b == "chain_command_block" || b == "repeating_command_block") {
        std::string const side = b + (on("conditional") ? "_conditional" : "_side");
        l = {{side, 180}, {side}, {b + "_front"}, {b + "_back"}, {side, 270}, {side, 90}};
        turnFront();
    } else if (b == "crafter" || b == "jigsaw") {
        if (b == "crafter") {
            bool const        lit = on("triggered"), now = on("crafting");
            std::string const s   = now ? "_crafting" : lit ? "_triggered" : "";
            l = {{"crafter_bottom"}, {"crafter_top" + s, 180}, {now ? "crafter_north_crafting" : "crafter_north"},
                 {lit || now ? "crafter_south_triggered" : "crafter_south"}, {"crafter_west" + s}, {"crafter_east" + s}};
        } else l = {{"jigsaw_side", 180}, {"jigsaw_lock"}, {"jigsaw_top"}, {"jigsaw_bottom"}, {"jigsaw_side", 270}, {"jigsaw_side", 90}};
        // "<front>_<top>": when the front is up or down, the second word says where the top went.
        std::string const o     = get("orientation");
        std::string const front = o.substr(0, o.find('_')), top = o.find('_') == o.npos ? std::string{} : o.substr(o.find('_') + 1);
        if (front == "down") l.x = 90, l.y = yOf(top);
        else if (front == "up") l.x = 270, l.y = (yOf(top) + 180) % 360;
        else l.y = yOf(front);
    } else if (ends("_glazed_terracotta")) {
        l   = {{b}, {b}, {b, 90}, {b, 270}, {b}, {b, 180}};
        l.y = (yOf(facing) + 180) % 360;
    } else if (b == "vault") {
        std::string const s   = get("vault_state");
        std::string const bad = on("ominous") ? "_ominous" : "";
        all(std::string(s == "inactive" || s.empty() ? "vault_side_off" : "vault_side_on") + bad);
        l.up    = {(s == "ejecting" ? "vault_top_ejecting" : "vault_top") + bad};
        l.down  = {"vault_bottom" + bad};
        l.north = {(s == "ejecting" || s == "unlocking" ? "vault_front_ejecting" : s == "active" ? "vault_front_on" : "vault_front_off") + bad};
        l.y     = yOf(facing);
    } else if (b == "trial_spawner") {
        std::string const s    = get("trial_spawner_state");
        std::string const bad  = on("ominous") ? "_ominous" : "";
        bool const        idle = s == "inactive" || s == "cooldown" || s.empty();
        all((idle ? "trial_spawner_side_inactive" : "trial_spawner_side_active") + bad);
        l.up   = {(s == "ejecting_reward" ? "trial_spawner_top_ejecting_reward" : idle ? "trial_spawner_top_inactive" : "trial_spawner_top_active") + bad};
        l.down = {"trial_spawner_bottom"};
    } else if (b == "red_mushroom_block" || b == "brown_mushroom_block" || b == "mushroom_stem") {
        auto side = [&](char const* k) { return Side{get(k) == "false" ? "mushroom_block_inside" : b}; };
        l = {side("down"), side("up"), side("north"), side("south"), side("west"), side("east")};
    } else if (b == "respawn_anchor") {
        std::string const n = get("charges").empty() ? "0" : get("charges");
        all("respawn_anchor_side" + n);
        l.up = {n == "0" ? "respawn_anchor_top_off" : "respawn_anchor_top"}, l.down = {"respawn_anchor_bottom"};
    } else if (b == "redstone_lamp") all(on("lit") ? "redstone_lamp_on" : "redstone_lamp");
    else if (ends("copper_bulb")) all(b + (on("lit") ? "_lit" : "") + (on("powered") ? "_powered" : ""));
    else if (b == "structure_block" && !get("mode").empty()) all("structure_block_" + get("mode"));
    else if (b == "suspicious_sand" || b == "suspicious_gravel") all(b + "_" + (get("dusted").empty() ? "0" : get("dusted")));
    else if (b == "fletching_table")
        l = {{"birch_planks"}, {"fletching_table_top"}, {"fletching_table_front"}, {"fletching_table_front"}, {"fletching_table_side"}, {"fletching_table_side"}};
    else if (b == "cartography_table")
        l = {{"dark_oak_planks"}, {"cartography_table_top"}, {"cartography_table_side3"}, {"cartography_table_side1"}, {"cartography_table_side2"}, {"cartography_table_side3"}};
    else if ((b == "mycelium" || b == "podzol") && on("snowy")) all("grass_block_snow"), l.up = {"snow"}, l.down = {"dirt"};
    else if (b == "chiseled_bookshelf") {
        all("chiseled_bookshelf_side"), l.up = l.down = {"chiseled_bookshelf_top"}, l.north = {"chiseled_bookshelf_empty"};
        l.y = yOf(facing);
    } else return std::nullopt;

    static char const* const names[6] = {"down", "up", "north", "south", "west", "east"};
    Side const*              sides[6] = {&l.down, &l.up, &l.north, &l.south, &l.west, &l.east};
    Json                     textures = Json::object(), faces = Json::object();
    for (int i = 0; i < 6; ++i) {
        std::string const t = tex(sides[i]->tex);
        if (t.empty()) return std::nullopt;
        textures[names[i]] = t;
        faces[names[i]]    = {{"texture", std::string("#") + names[i]}};
        if (sides[i]->rot) faces[names[i]]["rotation"] = sides[i]->rot;
    }
    textures["particle"] = textures["south"];
    if (b == "observer") faces["up"]["uv"] = {0, 16, 16, 0}; // its arrow points to the front
    Json elements = Json::array();
    if ((b == "piston" || b == "sticky_piston") && on("extended")) { // the head is another block: only the base is left
        textures["north"] = tex("piston_inner");
        for (char const* k : {"down", "up", "west", "east"}) faces[k]["uv"] = {0, 4, 16, 16};
        elements.push_back({{"from", {0, 0, 4}}, {"to", {16, 16, 16}}, {"faces", faces}});
    } else if (b == "chiseled_bookshelf") { // six places for books: each empty or filled
        textures["full"] = tex("chiseled_bookshelf_occupied");
        faces.erase("north");
        elements.push_back({{"from", {0, 0, 0}}, {"to", {16, 16, 16}}, {"faces", faces}});
        static int const at[4] = {0, 6, 11, 16}; // the columns in the picture
        for (int i = 0; i < 6; ++i) {
            int const         u0 = at[i % 3], u1 = at[i % 3 + 1], v0 = i / 3 * 8;
            std::string const k  = "slot_" + std::to_string(i) + "_occupied";
            elements.push_back({{"from", {16 - u1, 8 - v0, 0}}, {"to", {16 - u0, 16 - v0, 0}},
                                {"faces", {{"north", {{"texture", on(k.c_str()) ? "#full" : "#north"}, {"uv", {u0, v0, u1, v0 + 8}}}}}}});
        }
    } else elements.push_back({{"from", {0, 0, 0}}, {"to", {16, 16, 16}}, {"faces", faces}});
    if (b == "vault" || b == "trial_spawner") { // cages: through the bars you see the inside of the far side
        float const low = b == "vault" ? 3.002f : 0.002f, v = b == "vault" ? 13.f : 16.f;
        for (auto& [k, f] : faces.items()) f["uv"] = k == "up" || k == "down" ? Json{16, 0, 0, 16} : Json{16, 0, 0, v};
        elements.push_back({{"from", {15.998f, low, 0.002f}}, {"to", {0.002f, 15.998f, 15.998f}}, {"faces", faces}});
    }
    return VanillaCube{Json{{"textures", textures}, {"elements", elements}}.dump(), l.x, l.y};
}

} // namespace tessera::studio
