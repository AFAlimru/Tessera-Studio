// Tessera Studio - Bedrock's own vanilla textures, read from an installed game, so packs can be
// previewed the way the game draws them without Java Edition.
//
// Current games keep them in data/resource_packs/vanilla/__brarchive/textures/*.brarchive: a
// header (u64 magic, u32 count, u32 version), count entries of 256 bytes (u8 name length,
// name, u32 offset, u32 size at +248) and the files themselves (PNG or TGA) after that.
// Older games have them as loose files under data/resource_packs/vanilla/textures.
#pragma once

#include "core/java/JavaPack.h"

#include <array>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio {

class BedrockVanilla {
public:
    // The first installed game found (LeviLauncher instances, the Xbox app's folder), or null.
    static std::unique_ptr<BedrockVanilla> find();
    static std::unique_ptr<BedrockVanilla> load(std::filesystem::path const& vanillaPack);

    // A Java texture name ("block/comparator") as the game would draw it (Bedrock's name for it).
    std::optional<java::Image> texture(std::string const& javaName) const;

    // A picture by its path in the game ("textures/blocks/stone", no extension).
    std::optional<java::Image> image(std::string const& path) const { return decode(path); }
    // How the game moves a picture (flipbook_textures.json), as a Java .mcmeta ({"animation": ...}); null if it
    // stands still. By a Java texture name, or "bedrock:<path>".
    nlohmann::json animation(std::string const& name) const;
    // The six faces (down up north south west east) of a plain cube of this block, as texture names
    // for the TextureStore: "bedrock:textures/blocks/x" from blocks.json, else Java-style guesses.
    std::optional<std::array<std::string, 6>> cubeFaces(std::string const& bedrockName, std::string const& javaBlock) const;

    std::filesystem::path const& root() const { return mRoot; }
    // A model of the game ("geometry.bed"), as {"tw", "th", "bones"} (both file formats), or null.
    nlohmann::json const* geometry(std::string const& id) const {
        auto it = mGeometry.find(id);
        return it == mGeometry.end() ? nullptr : &it->second;
    }
    // Every picture path in the game (for finding names).
    std::vector<std::string> paths() const {
        std::vector<std::string> out;
        for (auto const& [k, v] : mFiles) out.push_back(k);
        return out;
    }
    size_t                       size() const { return mFiles.size(); }

private:
    std::optional<java::Image> decode(std::string const& path) const; // "textures/blocks/x" without extension
    bool has(std::string const& path) const { return mFiles.contains(path + ".png") || mFiles.contains(path + ".tga"); }
    bool hasTexture(std::string const& javaName) const;

    std::filesystem::path              mRoot;
    std::map<std::string, std::string> mFiles;   // "textures/blocks/x.png" -> bytes
    std::map<std::string, std::string> mTerrain; // short name -> "textures/blocks/x"
    std::map<std::string, nlohmann::json>            mFlipbooks; // "textures/blocks/x" -> {"animation": ...}
    std::map<std::string, std::array<std::string, 6>> mBlocks; // block -> short names per face
    std::map<std::string, nlohmann::json>            mGeometry; // "geometry.bed" -> {tw, th, bones}
};

// Uncompressed or RLE true-colour TGA (what Bedrock ships besides PNG).
std::optional<java::Image> decodeTga(std::string const& bytes);

} // namespace tessera::studio
