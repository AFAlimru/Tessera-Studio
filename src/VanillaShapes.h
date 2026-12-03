// Tessera Studio - 3D shapes for vanilla blocks that have no model to read (no Java Edition): slabs,
// stairs, fences, walls, panes, plates, torches, rods, doors, plants... Written here as Java-format
// models (Studio's own geometry), drawn with the game's own Bedrock textures.
#pragma once

#include "JavaModel.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio {

struct VanillaShape {
    std::vector<Placement>             placements; // models named "studio:<...>"
    std::map<std::string, std::string> models;     // name -> model JSON
};

// The shape of this block in this state, or nothing (a plain cube, or not known).
// `hasTexture` says whether a Java texture name ("block/oak_planks") can be drawn.
// `ownTexture`: the block's own picture when its Java name is not found (e.g. "bedrock:textures/blocks/flower_rose").
// `geometry`: the game's own model by identifier ("geometry.bed": {"tw", "th", "bones"}), used where
// the game draws the block with one (beds, heads).
std::optional<VanillaShape> vanillaShape(std::string const& javaBlock, State const& state,
                                         std::function<bool(std::string const&)> const& hasTexture, std::string const& ownTexture = {},
                                         std::function<Json const*(std::string const&)> const& geometry = {});

} // namespace tessera::studio
