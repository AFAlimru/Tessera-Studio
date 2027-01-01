// Tessera Studio - Java block models and blockstates read directly (for live editing), drawn as quads.
// The bake (Tessera's own baker) stays the reference for what the game shows; this is the editor's view.
#pragma once

#include "PackKit.h"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tessera::studio {

class BedrockVanilla;

// "minecraft:block/stone" / "block/stone" -> "block/stone"; other namespaces keep "ns:".
std::string normalName(std::string const& name);
// "block/stone" -> "assets/minecraft/<kind>/block/stone<ext>"
std::string assetPath(std::string const& name, char const* kind, char const* ext);

// Where models, blockstates and textures come from: the pack, then Java's vanilla jar, then
// Tessera's built-in models, then (textures) the game's own Bedrock textures.
struct Sources {
    java::Assets const*   pack = nullptr;
    java::Assets const*   jar  = nullptr;
    BedrockVanilla const* game = nullptr;
    // Models being edited, not saved yet: name -> JSON text (read before the pack).
    std::map<std::string, std::string> const* overrides = nullptr;
    // Shapes Studio wrote for vanilla blocks with no model ("studio:..." -> JSON text).
    std::map<std::string, std::string> const* shapes = nullptr;

    std::optional<std::string> readModel(std::string const& name, int* from = nullptr) const; // from: 1 pack 2 jar 3 builtin
    // from: 1 pack 2 jar 3 Tessera's built-in, given only for a block whose models the pack changes.
    std::optional<std::string> readBlockstate(std::string const& javaBlock, int* from = nullptr) const;
    // Whether the pack has this model or one it is built on.
    bool packChanges(std::string const& model) const;
};

// ---- pictures -------------------------------------------------------------------------------------

// Texture pictures by name, loaded once; pictures being painted live here too.
class TextureStore {
public:
    enum Source { None, Pack, Jar, Game, New };
    struct Entry {
        java::Image image;
        Source      source = None;
    };
    void         setSources(Sources const& s) { mSources = s; }
    Entry const& get(std::string const& name);          // loads on first use
    java::Image* edit(std::string const& name);         // the picture to change in place (loads it)
    void         put(std::string const& name, java::Image image, Source source);
    std::string  nameOf(java::Image const* image) const; // "" if not one of ours
    void         forget(std::string const& name);
    void         setSource(std::string const& name, Source s) { mEntries[name].source = s; }
    void         clear() { mEntries.clear(); }

private:
    Sources                      mSources;
    std::map<std::string, Entry> mEntries;
};

// ---- models ---------------------------------------------------------------------------------------

struct ModelFace {
    std::string          texture; // "#all" or a name
    std::array<float, 4> uv{};
    bool                 hasUv    = false;
    int                  rotation = 0;
    int                  tint     = -1;
};
struct ModelElement {
    std::array<float, 3>                    from{}, to{};
    bool                                    rotated = false;
    std::array<float, 3>                    origin{8, 8, 8};
    char                                    axis    = 'y';
    float                                   angle   = 0;
    bool                                    rescale = false;
    std::array<std::optional<ModelFace>, 6> faces; // down up north south west east
};
struct Model {
    bool                               found = false;
    std::map<std::string, std::string> textures; // variable -> "#other" or a name
    std::vector<ModelElement>          elements;
    std::vector<std::string>           chain; // the model and its parents
    std::string                        missing; // the first model of the chain that was not found
    std::string                        resolve(std::string ref) const; // "#all" -> "block/stone" ("" if unresolved)
};
Model loadModel(Sources const& sources, std::string const& name);
// A model file as JSON that is safe to work with: values of the wrong type (a number in quotes, a name that is a
// number) are put right, or left out where nothing can be made of them. Null when it is not JSON.
Json parseModel(std::string const& text);

// ---- blockstates ----------------------------------------------------------------------------------

using State = std::map<std::string, std::string>;

struct Placement {
    std::string model;
    int         x = 0, y = 0, z = 0; // degrees; x first, z last
    bool        uvlock = false;
    int         weight = 1;
    Json        written; // as in the file: keys Studio does not know are kept
    Json        toJson() const;
    static Placement fromJson(Json const& j);
};

struct Blockstate {
    bool                                                    multipart = false;
    std::vector<std::pair<std::string, std::vector<Placement>>> variants; // key ("facing=north,lit=true" / "")
    struct Part {
        Json                   when; // null: always
        std::vector<Placement> apply;
        Json                   written; // its other keys
    };
    std::vector<Part> parts;
    Json              written; // the file's other keys
    bool              hadVariants = true;

    static std::optional<Blockstate> parse(std::string const& text);
    Json                             toJson() const;
    // The variant entry this state uses (-1: none).
    int variantFor(State const& state) const;
    // Every placement drawn for this state (the first of weighted alternatives).
    std::vector<Placement> placementsFor(State const& state) const;
    std::vector<int>       partsFor(State const& state) const;
};
bool  keyMatches(std::string const& key, State const& state);
State parseKey(std::string const& key);
std::string stateKey(State const& state);

// A Java block's properties and their values (from the Java -> Bedrock table) and its default state.
struct BlockStates {
    std::vector<std::pair<std::string, std::vector<std::string>>> props;
    std::vector<State>                                            all;
    State                                                         defaults;
};
BlockStates const& statesOf(std::string const& javaBlock);
std::vector<std::string> const& javaBlocks(); // every Java block, sorted
std::string bedrockNameOf(std::string const& javaBlock);
// The Bedrock name and states a Java state turns into ("" if unknown).
std::pair<std::string, State> bedrockStateOf(std::string const& javaBlock, State const& state);

// ---- drawing ---------------------------------------------------------------------------------------

// Faces of the placed models, with their pictures (from the store) and the texture name of each.
struct Drawn {
    std::vector<Quad>        quads;
    std::vector<std::string> textures; // per quad
    std::vector<int>         elements;   // per quad: the element of its model (-1: not from a model)
    std::vector<int>         placements; // per quad: index into `placed` (-1: none)
    std::vector<Placement>   placed;     // the models drawn, as placed by the blockstate
    std::vector<std::string> missingModels;
};
Drawn drawPlacements(Sources const& sources, TextureStore& store, std::vector<Placement> const& placements, std::string const& javaBlock,
                     State const& state);
// A plain cube from Bedrock's own block textures (when there is no Java model to show).
Drawn drawBedrockCube(BedrockVanilla const* game, TextureStore& store, std::string const& javaBlock);
// What tints a tintindex face of this block (grass, leaves, water, redstone...).
uint32_t tintFor(std::string const& javaBlock, State const& state);

// A small isometric picture of quads (for icons).
java::Image rasterIcon(std::vector<Quad> const& quads, int size);

} // namespace tessera::studio
