// Tessera Studio - changes to a pack folder: textures in, blocks added, vanilla copied, files opened.
#pragma once

#include "PackKit.h"

#include <optional>
#include <string>
#include <vector>

namespace tessera::studio {

class BedrockVanilla;

// "My Stone (2).png" -> "my_stone_2": what Java resource names allow (a-z 0-9 _ - .).
std::string resourceName(std::string const& stem);

// Where a Java texture name ("block/stone") lives in a pack folder.
fs::path texturePath(fs::path const& packFolder, std::string const& javaName);

// Copies PNG files into textures/block/ (or item/); returns the Java names made ("block/x").
// A file that is not a readable PNG is skipped and named in `failed`.
std::vector<std::string> importTextures(fs::path const& packFolder, std::vector<fs::path> const& files, bool items,
                                        std::vector<std::string>& failed);

// The pack's own textures ("block/x", "item/y"...), from its file list.
std::vector<std::string> packTextures(java::Assets const& pack);

enum class Shape { All, Column, BottomTop, Orientable, Cross };
struct ShapeInfo {
    char const*              parent;   // "block/cube_all"
    std::vector<char const*> slots;    // texture variables ("all"; "end", "side"...)
};
ShapeInfo shapeInfo(Shape shape);

// Writes blockstates/<block>.json (one model for every state) and models/block/<block>.json.
bool addBlock(fs::path const& packFolder, std::string const& javaBlock, Shape shape, std::vector<std::string> const& textures);
bool hasBlockstate(java::Assets const& pack, std::string const& javaBlock);

// The vanilla picture of a Java texture name, as the bake would find it (Java jar first, then the game).
std::optional<std::string> vanillaPng(std::string const& javaName, java::Assets const* jar, BedrockVanilla const* game);

// Opens a file in the image editor (empty: the system's "edit", then "open").
bool openInEditor(fs::path const& file, fs::path const& editor);
void revealInExplorer(fs::path const& file);
bool moveToRecycleBin(fs::path const& file);

// Every file of a pack (a zip) written into a folder.
bool unpackTo(java::Assets const& pack, fs::path const& folder, size_t& files);

} // namespace tessera::studio
