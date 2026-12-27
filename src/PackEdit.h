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
// Did that leave letters out ("石頭" -> "texture")? Then other files can end up with the same name.
bool resourceNameLoses(std::string const& stem);
// The name, or name_2, name_3... : the first `taken` does not say yes to.
template <class Taken>
std::string freeName(std::string const& name, Taken&& taken) {
    std::string out = name;
    for (int n = 2; taken(out); ++n) out = name + "_" + std::to_string(n);
    return out;
}

// Where a Java texture name ("block/stone") lives in a pack folder.
fs::path texturePath(fs::path const& packFolder, std::string const& javaName);

// Copies PNG files into textures/block/ (or item/); returns the Java names made ("block/x").
// A file that is not a readable PNG is skipped and named in `failed`. Two files never end up as one picture, and a
// name that lost letters never takes a picture's place; a file named just like a picture of the pack replaces it
// (the old one goes to the Recycle Bin) or, with keepBoth, gets a number.
std::vector<std::string> importTextures(fs::path const& packFolder, std::vector<fs::path> const& files, bool items,
                                        std::vector<std::string>& failed, bool keepBoth = false);
// The files that would replace a different picture of the pack.
std::vector<std::string> importReplaces(fs::path const& packFolder, std::vector<fs::path> const& files, bool items);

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
// A picture or model under another name ("block/a" -> "block/b"), with its .mcmeta and light maps, and every file of
// the pack that names it changed too (only the names: the rest of those files stays as written). Nothing is lost
// halfway: the old file goes last. Returns how many files name it now; error: why it stopped
// (in: the words for "cannot be read").
std::optional<size_t> renameAsset(fs::path const& packFolder, java::Assets const& pack, bool model, std::string const& from, std::string const& to, std::string& error);
// The files that name it.
std::vector<std::string> assetUsers(java::Assets const& pack, bool model, std::string const& name);
bool hasBlockstate(java::Assets const& pack, std::string const& javaBlock);

// The vanilla picture of a Java texture name, as the bake would find it (Java jar first, then the game).
std::optional<std::string> vanillaPng(std::string const& javaName, java::Assets const* jar, BedrockVanilla const* game);

// Opens a file in the image editor (empty: the system's "edit", then "open").
bool openInEditor(fs::path const& file, fs::path const& editor);
void revealInExplorer(fs::path const& file);
bool moveToRecycleBin(fs::path const& file);

// Is this name of a file in an archive one that stays inside the folder it is written into?
bool staysInside(std::string const& name);
// Every file of a pack (a zip) written into a folder; `skipped`: those that cannot be read or would land outside it.
bool unpackTo(java::Assets const& pack, fs::path const& folder, size_t& files, size_t& skipped);

} // namespace tessera::studio
