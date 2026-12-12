#pragma once

#include "rules/ai_tactics.hpp"
#include "rules/platform_random.hpp"
#include "rules/theater_belief.hpp"

namespace ew4::rules {

// Inputs from the production pass and card definition 46. Normal callers use
// the deriving entry point in ai_production.hpp; this explicit form also lets
// the isolated original-query comparison supply its captured stage inputs.
struct AiStrategyContext {
    int transport_availability;
    int transport_money_price;
    int transport_industry_price;
    bool world_conquest = false;
    int directive_target = -1;
};

// Used both to compare planned routes and to guard the final march.
bool march_leaves_directive(const CombatSnapshot&, int country, int source, int destination,
                            int target, bool coord_handoff);

std::vector<AiCandidate> query_ai_strategic_candidates(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int active_country, int source,
    AiSearchBounds bounds, const AiStrategyContext& context, PlatformRandom& random,
    std::span<const std::uint8_t> visible = {}, const TheaterBeliefState* belief = nullptr);

// Original unit-selection stage. Recruitment and commander assignment precede
// this stage in the original outer AI and are not silently simulated here.
std::optional<AiPlan> plan_ai_unit(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    const AiStrategyContext& context, PlatformRandom& random,
    std::span<const std::uint8_t> visible = {}, const TheaterBeliefState* belief = nullptr);

} // namespace ew4::rules
