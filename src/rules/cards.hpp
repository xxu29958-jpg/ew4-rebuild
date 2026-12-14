#pragma once

#include "rules/combat_inputs.hpp"

namespace ew4::rules {

// Reformed urban recruiting offices can obtain basic mounts on the local market.
bool city_remounts(const CombatCountrySnapshot& country, const CombatTileSnapshot& tile);

std::optional<int> army_card(const CombatDefinitions& definitions, int army_type, int grade);
// Null target is the original target -1. Cost/affordability do not authorize
// placement or apply effects; callers must also check the card's actual action.
ResourceAmounts card_cost(const CombatDefinitions& definitions, int card,
                          const CombatTileSnapshot* target = nullptr);
// Price after cooldown and national affordability checks, before site eligibility.
std::optional<ResourceAmounts> affordable_card_cost(const CombatCountrySnapshot& country,
    const CombatDefinitions& definitions, int card, const CombatTileSnapshot* target = nullptr);
bool can_afford_card(const CombatCountrySnapshot& country, const CombatDefinitions& definitions,
                     int card, const CombatTileSnapshot* target = nullptr);
int ai_purchase_capacity(const CombatCountrySnapshot& country, const CombatDefinitions& definitions,
                         int type_or_card, int grade);

} // namespace ew4::rules
