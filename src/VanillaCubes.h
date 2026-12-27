// Tessera Studio - vanilla blocks that are whole cubes but look different with their state.
#pragma once

#include "JavaModel.h"

#include <functional>
#include <optional>
#include <string>

namespace tessera::studio {

struct VanillaCube {
    std::string model; // Java-format JSON
    int         x = 0, y = 0;
};
// The cube this block is in this state, or nothing (its state does not change it, or it is no cube).
// `tex`: the texture to draw for a Java block texture's name ("" when there is none).
std::optional<VanillaCube> vanillaCube(std::string const& block, State const& state, std::function<std::string(std::string const&)> const& tex);

} // namespace tessera::studio
