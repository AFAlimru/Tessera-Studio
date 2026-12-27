// Tessera Studio - packs on disk: opening, baking (Tessera's own baker), packaging.
// Adapted from tessera-tool's pack code (language-neutral here; the Studio words the errors).
#pragma once

#include "core/java/JavaPack.h"
#include "core/java/ZipAssets.h"

#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tessera::studio {

namespace fs = std::filesystem;
using Json   = nlohmann::json;

class BedrockVanilla;

std::string                u8(fs::path const& p);
fs::path                   pathOf(std::string const& s);
std::optional<std::string> readFile(fs::path const& p);
// Written whole or not at all: to a file beside it first, which then takes its place.
bool                       writeFile(fs::path const& p, std::string const& data);
// Why the last write that failed did, in the system's words ("" when it has none).
std::string                writeError();
// The files writeFile() works in: not part of a pack.
bool                       isTempFile(fs::path const& p);
// j[key], or `fallback` when it is missing or of another type (Json::value() throws then). For files others wrote.
template <class T>
T valueOr(Json const& j, char const* key, T fallback) {
    try {
        return j.value(key, fallback);
    } catch (Json::exception const&) {
        return fallback;
    }
}

enum class OpenError { None, NotFound, NotZip, NoPackRoot };

struct OpenedPack {
    std::unique_ptr<java::Assets> assets;
    std::string                   label;  // file or folder name
    std::string                   title;  // manifest name (or label)
    fs::path                      path;   // what was opened
    fs::path                      folder; // the pack root on disk when it is a folder (else empty)
};
std::optional<OpenedPack> openPack(fs::path const& path, OpenError& error);

// The pack's own Bedrock texture for a Java name ("block/stone"), or nothing.
std::optional<java::Image> packBedrockTexture(java::Assets const& pack, std::string const& javaName);

// The newest Java client jar under %APPDATA%\.minecraft\versions, or null.
std::unique_ptr<java::ZipAssets> openVanilla(fs::path& jar);

// One thing wrong with a file the block bake does not read. checkFiles() (PackCheck.h) finds them.
struct FileProblem {
    enum class Kind {
        NotJson,        // the file is not JSON Java can read
        Broken,         // a rule or definition that cannot be used; detail says why (the parser's words)
        Warning,        // it is used, but not all of it (the parser's words)
        TilesMissing,   // count of its tiles, detail the first
        PictureMissing,
        ModelMissing,
        LostBackslash,  // a regular expression whose "\" the .properties format drops
        NeighbourShape, // fence, wall, bars, chorus: the game keeps its own shape (detail: the block)
        GameDrawn,      // fire, fluids...: likewise
    } kind;
    std::string path; // in the pack
    std::string detail;
    size_t      count = 0;
};

struct Baked {
    java::BakeResult      result;
    Json                  rules = Json::array(); // the rules, parsed
    std::set<std::string> missingTextures;       // Java names ("block/foo")
    std::set<std::string> fromBedrock;           // drawn from the pack's own Bedrock textures
    std::set<std::string> fromGame;              // drawn from the game's own Bedrock textures
    long long             ms = 0;
    std::vector<FileProblem> fileProblems; // the files the bake does not read (PackCheck.h; filled by who asked)
};
// As the game bakes: the pack, then Java's vanilla assets when present, then the game's own textures.
// stop: set from another thread, it ends early (BakeStopped is thrown).
struct BakeStopped : std::exception {};
Baked bakePack(java::Assets const& pack, java::Assets const* vanilla, BedrockVanilla const* game, std::atomic<bool> const* stop = nullptr);

// A quad to draw (block space 0..1), its picture and how it is lit.
struct Quad {
    java::Image const*    tex = nullptr;
    std::array<float, 12> p{};
    std::array<float, 8>  uv{};
    int                   dir  = -1; // 0 down 1 up 2 north 3 south 4 west 5 east, -1 tilted
    uint32_t              tint = 0xFFFFFF;
};
// The quads a baked rule draws (empty: it changes nothing visible here). blockTint: the colour the game
// gives this block's tinted faces (grass, leaves...).
std::vector<Quad> ruleQuads(Json const& rule, std::map<std::string, java::Image> const& textures, uint32_t blockTint = 0xFFFFFF);
// "facing=north, powered=true" (empty: every state).
std::string whenText(Json const& rule);

std::string newUuid();
// A new pack folder: manifest.json (new UUIDs) and the Java-format folders.
bool createPack(fs::path const& dir, std::string const& name, std::string const& description);
// The folder zipped as a .mcpack (a manifest is added when the folder has none). All of it or nothing: `unreadable`
// lists the files that could not be read.
bool exportMcpack(fs::path const& folder, fs::path const& out, std::string const& name, size_t& files, std::vector<std::string>& unreadable);

} // namespace tessera::studio
