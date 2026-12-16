#pragma once

#include "rules/combat_inputs.hpp"

#include <span>
#include <vector>

namespace ew4::rules::supply {
struct Restoration {
    int clear_tile = -1;
    int cost = -1;
    bool operator==(const Restoration&) const = default;
};

// One projected world, never the hidden settlement. Row zero keeps every
// tile intact. Following rows, in discovery order, each remove one visible
// hostile presence and restore access only where ownership can change.
// A newly taken site does not operate as a source during that settlement.
std::vector<Restoration> estimate_restorations(const CombatSnapshot& board, const CombatDefinitions& defs,
                                              int country, std::span<const std::uint8_t> visible,
                                              int land_target);
} // namespace ew4::rules::supply
