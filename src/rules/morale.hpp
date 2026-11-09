#pragma once

#include "rules/combat_inputs.hpp"

namespace ew4::rules {

// These writers publish the effective value consumed by attacks and damage.
// They do not create a separate UI/AI copy of morale.
void recalculate_morale(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                        const CombatCountrySnapshot& country);
// Morale portion of the original unit-turn reset, not the whole turn executor.
void advance_morale_turn(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                         const CombatCountrySnapshot& country);
void set_morale(CombatUnitSnapshot& unit, const CombatDefinitions& definitions, std::int32_t value);
void add_morale(CombatUnitSnapshot& unit, const CombatDefinitions& definitions, std::int32_t change);
bool set_morale_situation(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                          const CombatCountrySnapshot& country, std::int32_t situation);

// The original predicates differ: opposed pairs count neutral-group units and
// inactive tiles, whereas enclosure skips inactive neighbors and excludes group 4.
bool has_opposed_enemies(const CombatSnapshot& position, std::int32_t tile);
bool is_surrounded(const CombatSnapshot& position, std::int32_t tile);

// Original death/move consumers refresh the tile and its six neighbors. A bad
// reference fails before any unit is changed. Only changed situations refresh.
std::vector<std::int32_t> update_neighbor_morale(CombatSnapshot& position,
                                               const CombatDefinitions& definitions, std::int32_t tile);

} // namespace ew4::rules
