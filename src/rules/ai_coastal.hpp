#pragma once

#include "rules/ai_tactics.hpp"
#include "rules/theater_belief.hpp"

namespace ew4::rules {
struct CoastalAssignment {
    int objective;
    int destination;
    bool embark_transport = false;
};

bool targets_hostile_fleet(const CombatSnapshot& board,int country,const FrontOrder& order);
bool targets_hostile_fleet(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                           const FrontOrder& order, std::span<const std::uint8_t> visible = {},
                           const TheaterBeliefState* belief = nullptr);

void assign_overseas_expedition(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                const FrontOrder& previous, FrontOrder& next,
                                std::span<const std::uint8_t> visible = {},
                                const TheaterBeliefState* belief = nullptr,
                                std::span<const std::uint64_t> surge_roles = {});

// Choose a shared island objective and one legal move for this unit.
// Ports and cities are read from the live board, including changes of control.
std::optional<CoastalAssignment> coastal_assignment(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country,
    int source, const FrontOrder& front, std::span<const int> landings,
    std::span<const std::uint8_t> visible = {},
    const TheaterBeliefState* belief = nullptr);
} // namespace ew4::rules
