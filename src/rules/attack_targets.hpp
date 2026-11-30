#pragma once

#include "rules/combat_inputs.hpp"
#include <span>

namespace ew4::rules {

// Original action indicator. It is deliberately not a legal-attack predicate:
// the attack fallback does not test morale, unlike target generation.
bool has_available_action(const CombatSnapshot& position, std::int32_t source);

// Original planning query: source supplies the unit's state and definition,
// origin supplies a possibly hypothetical firing position. Does not test
// enemy relationship, active country, movement reachability or UI busy state.
bool attack_range_allows(const CombatSnapshot& position, const CombatDefinitions& definitions,
                         std::int32_t source, std::int32_t origin, std::int32_t target);

// Original target generator, in row-major order. UI and command authorization
// are separate consumers; this query alone does not authorize an action.
std::vector<std::int32_t> attack_targets(const CombatSnapshot& position,
                                         const CombatDefinitions& definitions, std::int32_t source);
// Restrict the same query to the visible tiles of an existing planning decision.
std::vector<std::int32_t> attack_targets(const CombatSnapshot& position,
                                         const CombatDefinitions& definitions, std::int32_t source,
                                         std::span<const std::uint8_t> visible);
void refresh_country_attack_cache(CombatSnapshot& position, const CombatDefinitions& definitions,
                                   std::int32_t country);

} // namespace ew4::rules
