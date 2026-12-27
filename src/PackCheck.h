// Tessera Studio - what is wrong with the files the block bake does not read: connected texture rules, item icon
// rules, item definitions, and block states of blocks the game draws in its own way. The Check panel lists them.
#pragma once

#include "PackKit.h"

#include <string>
#include <vector>

namespace tessera::studio {

// Safe on any thread. `game` may be null, `vanilla` too.
std::vector<FileProblem> checkFiles(java::Assets const& pack, java::Assets const* vanilla, BedrockVanilla const* game);

} // namespace tessera::studio
