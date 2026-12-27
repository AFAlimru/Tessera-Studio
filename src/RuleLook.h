#pragma once

// Tessera Studio - which baked rule a Java state gets, and whether two drawings of a block look alike.

#include "PackKit.h"

#include <map>
#include <string>
#include <vector>

namespace tessera::studio {

// The Java property behind a state Tessera works out itself ("tessera:pane_north" -> "north",
// "tessera:signal" -> "power"); empty: the key is a Bedrock state.
std::string javaPropertyOf(std::string const& key);

// Pictures made for the game's view: grass sides with the biome's colour drawn in (by picture and colour).
using MaskedPictures = std::map<std::pair<java::Image const*, uint32_t>, java::Image>;

// A baked rule as the game shows it. A rule with a shape is drawn from it; one with only pictures leaves
// the block its vanilla shape (`own`; empty: a plain cube) and the biome's colour on the faces the game tints.
std::vector<Quad> gameQuads(Json const& rule, std::map<std::string, java::Image> const& textures, std::vector<Quad> const& own,
                            uint32_t blockTint, MaskedPictures& masked);

// The share of the picture (0..1) in which two drawings of a block differ, seen straight from its six
// sides. The baker cuts faces where pictures overlap and nudges them apart, so the faces of a right bake
// need not equal the editor's one by one: what shows must.
double lookDifference(std::vector<Quad> const& a, std::vector<Quad> const& b);
// Those pictures side by side (down, up, north, south, west, east), `a` over `b`.
java::Image lookSheet(std::vector<Quad> const& a, std::vector<Quad> const& b);

} // namespace tessera::studio
