#pragma once
#include "rules/battle_outcome.hpp"
#include "rules/battle_random.hpp"

namespace ew4::rules {
// Execute the effect after its caller resolves the affected country. Does not
// choose trigger eligibility, consume an event, or show a dialogue. Call within
// the enclosing command transaction. Returns units whose morale was written.
std::vector<std::int32_t> apply_trigger_effect(CombatSnapshot& position, const CombatDefinitions& definitions,
                                              const TriggerEventSnapshot& event, std::int32_t country,
                                              BattleRandom& random);
}
