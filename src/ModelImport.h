// Tessera Studio - 3D models into a pack: Java block models (.json, with their PNGs next to them)
// and Blockbench projects (.bbmodel, textures inside), written as Java block models.
#pragma once

#include "PackKit.h"

#include <string>
#include <vector>

namespace tessera::studio {

struct ImportedModel {
    std::string              model;    // "block/<name>"
    std::vector<std::string> textures; // "block/<name>..." written
    std::vector<std::string> notes;    // things that could not be kept (shown to the person)
};

// Writes models/block/<name>.json (and textures) into the pack folder; empty model on failure (error set).
ImportedModel importModel(fs::path const& packFolder, fs::path const& file, std::string& error);

} // namespace tessera::studio
