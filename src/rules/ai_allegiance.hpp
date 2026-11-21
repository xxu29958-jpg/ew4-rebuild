#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {

inline int group_of(const CombatSnapshot& position, const CombatTileSnapshot& tile) {
    return tile.country ? position.countries.at(*tile.country).relationship_group : 5;
}

inline bool hostile(int own_group, int other_group) {
    return own_group != other_group && other_group != 4 && other_group != 5;
}

} // namespace ew4::rules
