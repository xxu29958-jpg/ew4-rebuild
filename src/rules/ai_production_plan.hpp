#pragma once

#include "rules/ai_production.hpp"

namespace ew4::rules {

enum class AiProductionCategory { land = 0, navy = 33, fortress = 38,
                                  installation = 41, upgrade = 44, transport = 46 };

// For plans returned by production only. Geography determines distance.
// The account paying for the proposed purchase governs its budget.
struct ProductionAccount {
    int site;
    int sector;
};
ProductionAccount production_account(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     int country, const AiPlan& plan);

// Original production branch, before commander/unit fallback. Planning reads
// authoritative state and advances only the platform random stream. A proposed
// card is not a purchase; execution must still apply the card command checks.
std::optional<AiPlan> plan_ai_production_category(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    const AiProductionAvailability& availability, AiProductionCategory category,
    PlatformRandom& random, std::span<const std::uint8_t> visible = {});

// Normal production stage: derive availability, select one weighted branch,
// then ask it for a plan. No plan means the scheduler must continue with the
// commander stage and then the unit stage, rather than end the country turn.
std::optional<AiPlan> plan_ai_production(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    PlatformRandom& random, std::span<const std::uint8_t> visible = {});

} // namespace ew4::rules
