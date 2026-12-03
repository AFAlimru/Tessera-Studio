// Tessera Studio - packs on disk: opening, baking (Tessera's own baker), packaging.
// Adapted from tessera-tool's pack code (language-neutral here; the Studio words the errors).
#pragma once

#include "core/java/JavaPack.h"
#include "core/java/ZipAssets.h"

#include <nlohmann/json.hpp>

#include <array>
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
bool                       writeFile(fs::path const& p, std::string const& data);

enum class OpenError { None, NotFound, NotZip, NoPackRoot };

struct OpenedPack {
    std::unique_ptr<java::Assets> assets;
    std::string                   label;  // file or folder name
    std::string                   title;  // manifest name (or label)
    fs::path                      path;   // what was opened
    fs::path                      folder; // the pack root on disk when it is a folder (else empty)
};
std::optional<OpenedPack> openPack(fs::path const& path, OpenError& error);

// The newest Java client jar under %APPDATA%\.minecraft\versions, or null.
std::unique_ptr<java::ZipAssets> openVanilla(fs::path& jar);

struct Baked {
    java::BakeResult      result;
    Json                  rules = Json::array(); // the rules, parsed
    std::set<std::string> missingTextures;       // Java names ("block/foo")
    std::set<std::string> fromBedrock;           // drawn from the pack's own Bedrock textures
    std::set<std::string> fromGame;              // drawn from the game's own Bedrock textures
    long long             ms = 0;
};
// As the game bakes: the pack, then Java's vanilla assets when present, then the game's own textures.
Baked bakePack(java::Assets const& pack, java::Assets const* vanilla, BedrockVanilla const* game);

// A quad to draw (block space 0..1), its picture and how it is lit.
struct Quad {
    java::Image const*    tex = nullptr;
    std::array<float, 12> p{};
    std::array<float, 8>  uv{};
    int                   dir  = -1; // 0 down 1 up 2 north 3 south 4 west 5 east, -1 tilted
    uint32_t              tint = 0xFFFFFF;
};
// The quads a baked rule draws (empty: it changes nothing visible here).
std::vector<Quad> ruleQuads(Json const& rule, std::map<std::string, java::Image> const& textures);
// "facing=north, powered=true" (empty: every state).
std::string whenText(Json const& rule);

std::string newUuid();
// A new pack folder: manifest.json (new UUIDs) and the Java-format folders.
bool createPack(fs::path const& dir, std::string const& name, std::string const& description);
// The folder zipped as a .mcpack (a manifest is added when the folder has none).
bool exportMcpack(fs::path const& folder, fs::path const& out, std::string const& name, size_t& files);

} // namespace tessera::studio
