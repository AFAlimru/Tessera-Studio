// Tessera Studio - item ids for the item pickers, from the names the game's language file has.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tessera::studio {

// The item a line of the language file names ("item.horsearmoriron.name" -> "iron_horse_armor", as Java and the
// game's commands call it); "" when the line is not an item, or is one of the Education edition's.
std::string itemIdOf(std::string_view langKey);

// A block nobody can hold: a crop, a wall torch, water... (It has no item, so no item rule can match it.)
bool blockWithoutItem(std::string_view block);

// Where the game's own pictures of an item may be, below textures/items/, when they are named otherwise.
std::vector<std::string> bedrockItemPictures(std::string_view item);

} // namespace tessera::studio
