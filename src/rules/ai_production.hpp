#pragma once

#include "rules/ai_strategy.hpp"
#include "rules/cards.hpp"

namespace ew4::rules {

struct AiProductionAvailability {
    std::array<int,6> category_flags{1,1,1,1,1,1};
    std::array<int,22> recruitment;
    std::array<int,3> installations; // Trench, bunker, fence (original slot order).
    int transport=-1;
};

AiProductionAvailability ai_production_availability(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country);
AiStrategyContext ai_strategy_context(const CombatDefinitions& definitions,
                                     const AiProductionAvailability& availability);

// Unit stage with production-derived transport input and loaded card prices.
// This still does not perform the original preceding production/commander plan.
std::optional<AiPlan> plan_ai_unit(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds, PlatformRandom& random,
    bool world_conquest = false, std::span<const std::uint8_t> visible = {},
    const TheaterBeliefState* belief = nullptr, int directive_target = -1);

} // namespace ew4::rules
