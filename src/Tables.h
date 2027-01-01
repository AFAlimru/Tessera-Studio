// Tessera Studio - the block tables Tessera reads (Java block states to Bedrock's), carried in the program.
#pragma once

namespace tessera::studio {
// Lays them down in dataDir()/tables and lets Tessera's core load them from there; call once, before
// anything asks for a block. False when that failed (the log says why): no block is known then.
bool loadTables();
} // namespace tessera::studio
