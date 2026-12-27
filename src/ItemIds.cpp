#include "ItemIds.h"

#include <algorithm>
#include <map>

namespace tessera::studio {

namespace {

bool plainId(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Keys that are not the item's id (older names); "" leaves the line out.
std::map<std::string_view, std::string_view> const kKeys = {
    {"appleEnchanted", "enchanted_golden_apple"},
    {"bucketAxolotl", "axolotl_bucket"},
    {"bucketFish", "cod_bucket"},
    {"bucketLava", "lava_bucket"},
    {"bucketPowderSnow", "powder_snow_bucket"},
    {"bucketPuffer", "pufferfish_bucket"},
    {"bucketSalmon", "salmon_bucket"},
    {"bucketSulfurCube", "sulfur_cube_bucket"},
    {"bucketTadpole", "tadpole_bucket"},
    {"bucketTropical", "tropical_fish_bucket"},
    {"bucketWater", "water_bucket"},
    {"carrotOnAStick", "carrot_on_a_stick"},
    {"chorus_fruit_popped", "popped_chorus_fruit"},
    {"clownfish", "tropical_fish"},
    {"cooked_fish", "cooked_cod"},
    {"darkoak_sign", "dark_oak_sign"},
    {"disc_fragment", "disc_fragment_5"},
    {"emptyMap", "map"},
    {"fireball", "fire_charge"},
    {"fireworks", "firework_rocket"},
    {"fireworksCharge", "firework_star"},
    {"fish", "cod"},
    {"frame", "item_frame"},
    {"glow_frame", "glow_item_frame"},
    {"horsearmordiamond", "diamond_horse_armor"},
    {"horsearmorgold", "golden_horse_armor"},
    {"horsearmoriron", "iron_horse_armor"},
    {"horsearmorleather", "leather_horse_armor"},
    {"map", "filled_map"},
    {"melon", "melon_slice"},
    {"milk", "milk_bucket"},
    {"minecartFurnace", "furnace_minecart"},
    {"muttonCooked", "cooked_mutton"},
    {"muttonRaw", "mutton"},
    {"netherStar", "nether_star"},
    {"netherbrick", "nether_brick"},
    {"porkchop_cooked", "cooked_porkchop"},
    {"reeds", "sugar_cane"},
    {"speckled_melon", "glistering_melon_slice"},
    {"steak", "cooked_beef"},
    {"totem", "totem_of_undying"},
    {"turtle_shell_piece", "turtle_scute"},
    {"wooden_door", "oak_door"},
    // Not items of their own, or only in the Education edition.
    {"banner_pattern", ""},
    {"camera", ""},
    {"leaves", ""},
    {"lodestonecompass", ""},
    {"photo", ""},
    {"portfolio", ""},
    {"record", ""},
    {"ruby", ""},
    {"smithing_template", ""},
};

std::map<std::string_view, std::string_view> const kEggs = {
    {"evocation_illager", "evoker"}, {"tropicalfish", "tropical_fish"}, {"zombie_pigman", "zombified_piglin"},
    {"agent", ""}, {"npc", ""}, {"unknown", ""}, {"villager_v2", ""}, {"zombie_villager_v2", ""},
};

// The first dyes were other items: their new selves have keys ending in _new.
std::map<std::string_view, std::string_view> const kDyes = {
    {"black", "ink_sac"}, {"blue", "lapis_lazuli"}, {"brown", "cocoa_beans"}, {"white", "bone_meal"}, {"lightBlue", "light_blue_dye"}, {"silver", "light_gray_dye"},
};

std::string_view renamed(std::map<std::string_view, std::string_view> const& m, std::string_view s) {
    auto const it = m.find(s);
    return it == m.end() ? s : it->second;
}

} // namespace

std::string itemIdOf(std::string_view key) {
    if (key == "entity.splash_potion.name") return "potion"; // (the text is just "Potion")
    if (key == "entity.lingering_potion.name") return "lingering_potion";
    if (!key.starts_with("item.")) return {};
    key.remove_prefix(5);
    if (key == "bundle" || (key.ends_with("_bundle") && plainId(key))) return std::string(key); // (without ".name")
    if (key.starts_with("record_") && key.ends_with(".desc")) {
        std::string_view const disc = key.substr(7, key.size() - 12);
        return plainId(disc) ? "music_disc_" + std::string(disc) : std::string{};
    }
    if (!key.ends_with(".name")) return {};
    key.remove_suffix(5);
    if (auto const it = kKeys.find(key); it != kKeys.end()) return std::string(it->second);
    if (plainId(key)) return std::string(key);
    if (key.starts_with("spawn_egg.entity.")) {
        std::string_view const mob = renamed(kEggs, key.substr(17));
        return plainId(mob) ? std::string(mob) + "_spawn_egg" : std::string{};
    }
    if (key.starts_with("dye.")) {
        std::string_view color = key.substr(4);
        if (auto const it = kDyes.find(color); it != kDyes.end()) return std::string(it->second);
        if (color.ends_with("_new")) color.remove_suffix(4);
        return plainId(color) ? std::string(color) + "_dye" : std::string{};
    }
    for (bool const chest : {false, true}) {
        std::string_view const head = chest ? "chest_boat." : "boat.";
        if (!key.starts_with(head)) continue;
        std::string_view wood = key.substr(head.size());
        if (wood == "big_oak") wood = "dark_oak";
        return plainId(wood) ? std::string(wood) + (chest ? "_chest" : "") + (wood == "bamboo" ? "_raft" : "_boat") : std::string{};
    }
    return {};
}

bool blockWithoutItem(std::string_view b) {
    static constexpr std::string_view whole[] = {
        "air", "bamboo_sapling", "beetroots", "big_dripleaf_stem", "bubble_column", "candle_cake", "carrots", "cave_vines", "cocoa", "end_gateway", "end_portal", "fire",
        "frosted_ice", "lava", "melon_stem", "moving_piston", "nether_portal", "piston_head", "potatoes", "powder_snow", "pumpkin_stem", "redstone_wire", "soul_fire",
        "sweet_berry_bush", "tall_seagrass", "tripwire", "water",
    };
    if (std::find(std::begin(whole), std::end(whole), b) != std::end(whole)) return true;
    return b.starts_with("potted_") || b.starts_with("attached_") || b.starts_with("wall_") || b.find("_wall_") != std::string_view::npos || b.ends_with("_air") ||
           b.ends_with("_candle_cake") || b.ends_with("_cauldron") || b.ends_with("_crop") || b.ends_with("_vines_plant") || b == "kelp_plant";
}

std::vector<std::string> bedrockItemPictures(std::string_view item) {
    static std::map<std::string_view, std::string_view> const other = {
        {"spawn_egg_magma_cube", "lava_slime"}, {"spawn_egg_mooshroom", "mushroomcow"}, {"spawn_egg_tropical_fish", "clownfish"}, {"spawn_egg_zombified_piglin", "pigzombie"},
        {"dye_light_gray", "silver"}, {"boat_dark_oak", "darkoak"}, {"bucket_tropical_fish", "tropical"},
    };
    std::vector<std::string> out;
    auto cut = [&](std::string_view end, std::string_view& rest) {
        if (!item.ends_with(end)) return false;
        rest = item.substr(0, item.size() - end.size());
        return true;
    };
    auto old = [&](std::string const& kind, std::string_view what) {
        auto const it = other.find(kind + std::string(what));
        return std::string(it == other.end() ? what : it->second);
    };
    std::string_view what;
    if (cut("_spawn_egg", what)) {
        out.push_back("spawn_eggs/spawn_egg_" + std::string(what));
        std::string mob = old("spawn_egg_", what);
        out.push_back("egg_" + mob);
        std::erase(mob, '_'); // (egg_polarbear)
        out.push_back("egg_" + mob);
    } else if (cut("_dye", what)) {
        out.push_back("dye_powder_" + std::string(what) + "_new"); // (without it: the ink sac, bone meal...)
        out.push_back("dye_powder_" + old("dye_", what));
    } else if (cut("_bucket", what)) {
        out.push_back("bucket_" + old("bucket_", what));
    } else if (cut("_boat", what)) {
        out.push_back("boat_" + old("boat_", what));
    } else if (item.starts_with("music_disc_")) {
        out.push_back("record_" + std::string(item.substr(11)));
    } else if (item.starts_with("cooked_")) {
        out.push_back(std::string(item.substr(7)) + "_cooked");
    } else {
        out.push_back(std::string(item) + "_raw");
    }
    return out;
}

} // namespace tessera::studio
