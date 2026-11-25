#pragma once

#include "rules/ai_combat_forecast.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/theater_belief.hpp"

namespace ew4::rules {

// A local combat, objective or recovery decision. Without an engagement the
// caller continues the original long-range and transport planner.
std::optional<AiPlan> plan_ai_engagement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                        int country, AiSearchBounds bounds, const AiUnitRequest& request,
                                        const FrontOrder* order = nullptr,
                                        std::span<const std::uint8_t> visible = {},
                                        const TheaterBeliefState* belief = nullptr);

} // namespace ew4::rules
