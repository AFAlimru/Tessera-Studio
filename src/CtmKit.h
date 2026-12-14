// Tessera Studio - connected textures (OptiFine CTM) for the 連接材質 mode: the pack's rules, a
// sample build drawn the way Tessera draws it in the game, tiles made from a block's own texture,
// and the .properties file written back.
#pragma once

#include "PackKit.h"

#include "core/ctm/Ctm.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio::ctmkit {

inline constexpr char const* kDir = "assets/minecraft/optifine/ctm/";

// One .properties file of the pack.
struct RuleFile {
    std::string              path; // "assets/minecraft/optifine/ctm/glass/glass.properties"
    std::string              text;
    std::optional<ctm::Rule> rule; // null: it could not be read (error says why)
    std::string              error;
};
std::vector<RuleFile> loadRules(java::Assets const& pack);

// A tile's picture as the Studio names pictures: "optifine/ctm/glass/0" for one beside the rule,
// "block/glass" for one among the textures (TextureStore and the painter use these names).
std::string tileName(std::string const& packPath);
std::string tilePath(std::string const& name); // and back

// The tiles a method uses (0: the user says how many: random, repeat).
int tileCount(ctm::Method m);
bool isOverlay(ctm::Method m);

// The sample builds of the preview.
enum class Shape { Wall, Floor, Pillar, Cube, Row };
inline constexpr int kShapeCount = 5;

// The sample, drawn: quads in block space at true size, the middle block at 0..1, the bottom at y 0.
struct Sample {
    std::array<float, 3>            min{}, max{1, 1, 1}; // the blocks' box
    std::vector<Quad>               quads;
    std::vector<int>                tile;  // per quad: the rule's tile it shows (-1: the block's own texture)
    std::vector<std::array<int, 3>> cell;  // per quad: the block it belongs to
    std::vector<int>                face;  // per quad: 0..5 (ctm::Dir)
    std::vector<uint8_t>            mask;  // per quad: the neighbours the face's tile was chosen by (ctm::Left...)
    std::vector<uint8_t>            maskKind; // 0: none, 1: blocks of the same kind, 2: other blocks (an overlay), 3: an other block itself
};
// tiles[i]: the picture of tile i (null when it has none yet); base: the block's own texture,
// other: the picture of the neighbouring blocks an overlay draws against.
Sample buildSample(ctm::Rule const& rule, std::vector<java::Image const*> const& tiles, java::Image const* base,
                   java::Image const* other, Shape shape);

// Tiles made from a block's texture: the border (`border` pixels wide) taken away on every
// side that connects, its corners kept where the diagonal does not (OptiFine's look).
// Overlay methods get empty (see-through) tiles of the same size; fixed, random and repeat
// copies of the texture.
std::vector<java::Image> makeTiles(ctm::Method m, java::Image const& base, int border, int count);
// The connections a tile stands for (a neighbour mask: ctm::Left...), -1 when it has none.
int tileMask(ctm::Method m, int tile);

// A small flat wall (5 x 4 blocks, `cell` pixels each) with the method's tiles joined the way the game
// joins them; overlays get a few blocks of another kind (`other`, or base darker) to lie against.
// Random, repeat and top tiles get a colour each (they start as copies of one picture).
java::Image wallPicture(ctm::Method m, std::vector<java::Image> const& tiles, java::Image const& base, java::Image const& other, int cell,
                        int repeatW = 2, int repeatH = 2);

// The form of the properties editor.
struct Form {
    ctm::Method method      = ctm::Method::Ctm;
    std::string tiles;       // "0-46"
    std::string matchBlocks; // "glass white_stained_glass"
    std::string matchTiles;
    uint8_t     faces      = ctm::kAllDirs;
    int         connect    = 0; // 0 block, 1 tile, 2 state
    bool        innerSeams = false;
    int         weight     = 0;
    int         width = 0, height = 0; // repeat
    std::string weights;               // random
    std::string connectBlocks;         // overlay
    std::string biomes, heights;
};
Form formOf(ctm::Rule const& rule, std::string const& text);
// The file with the form's keys set (other lines kept as they are; empty values dropped).
std::string writeForm(Form const& f, std::string const& oldText);

} // namespace tessera::studio::ctmkit
