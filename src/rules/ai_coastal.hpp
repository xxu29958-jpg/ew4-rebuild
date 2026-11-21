#pragma once

#include "rules/ai_tactics.hpp"

namespace ew4::rules {
struct CoastalAssignment {
    int objective;
    int destination;
};

bool targets_hostile_fleet(const CombatSnapshot& board,int country,const FrontOrder& order);

void assign_overseas_expedition(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                const FrontOrder& previous, FrontOrder& next);

// Choose a shared island objective and one legal move for this unit.
// Ports and cities are read from the live board, including changes of control.
std::optional<CoastalAssignment> coastal_assignment(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country,
    int source, const FrontOrder& front, std::span<const int> landings);
} // namespace ew4::rules
