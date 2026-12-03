// Tessera Studio - changes to a blockstate (the Java file that says which model each state uses).
#pragma once

#include "JavaModel.h"

#include <optional>
#include <string>
#include <vector>

namespace tessera::studio {

// The property that turns the block ("facing", "axis", "horizontal_facing"...), or "".
std::string directionProperty(BlockStates const& states);

// The same look turned to every other value of the direction property, from the state shown now.
// Returns how many entries were written (0: nothing to do; error says why).
int applyToDirections(Blockstate& bs, std::string const& javaBlock, State const& state, std::string const& prop, std::string& error);

// Variants keyed by fewer properties become one entry per state, so each state can be set alone.
bool splitVariants(Blockstate& bs, std::string const& javaBlock);

// A blockstate file to start editing a block the pack does not have yet: Java's own (with its
// models copied in) when Java Edition is there, else a cube of the game's own Bedrock textures.
// Returns false when neither is possible.
bool startBlock(fs::path const& packFolder, Sources const& sources, TextureStore& store, std::string const& javaBlock, std::string& note);

bool saveBlockstate(fs::path const& packFolder, std::string const& javaBlock, Blockstate const& bs);

} // namespace tessera::studio
