#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/headquarters.hpp"

namespace ew4::rules {

CommanderSnapshot make_headquarters_commander(const CombatDefinitions& definitions, int id);
// Original battle entry drops only IDs no longer owned by the global HQ.
// A dead but still owned commander remains used for this battle.
void reconcile_headquarters_deployments(CombatCountrySnapshot& country, const HeadquartersState& headquarters);
// Low-level owned-state attachment; menu recruitment/deployment eligibility is a separate consumer.
bool attach_headquarters_commander(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                                   HeadquartersState& headquarters, int id);
// Main-menu HQ changes are reconciled with suspended units as the original
// save reader binds their saved commander IDs to the current HQ roster.
void rebind_headquarters_commander(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                                  std::optional<CommanderSnapshot> commander);

CommanderSnapshot make_scenario_commander(const CombatDefinitions& definitions, int id);
// Original scenario attachment, also used while loading. Retains the two HP
// truncations and resets only positive movement. HQ ownership is not inferred.
void attach_scenario_commander(CombatUnitSnapshot& unit, const CombatDefinitions& definitions, int id);

int ready_tavern_offers(const TavernSnapshot& tavern, int round);
bool can_purchase_tavern_commander(const CombatSnapshot& position, const BattleRulesContext& battle,
                                  const HeadquartersState& headquarters, int target, int offer_index);
// Command 9: building facility, selected offer, unlock round and balances are
// checked against current state. Charges the tile owner; AI pays nothing.
// The caller's legal-target/UI checks and profile persistence are separate.
bool execute_tavern_purchase(CombatSnapshot& position, const CombatDefinitions& definitions,
                            BattleRulesContext& battle, HeadquartersState& headquarters,
                            int target, int offer_index);

} // namespace ew4::rules
