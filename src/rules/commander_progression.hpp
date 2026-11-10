#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
enum class CommanderPromotion { rank, nobility, maximum };
int commander_promotion_cost(const CommanderSnapshot &commander, CommanderPromotion promotion);
// Raw original transaction. UI does not expose zero-cost/maxed offers.
// Paid promotion changes commander fields only; deployed strength is refreshed
// by the existing turn/experience consumers, not immediately by this purchase.
bool purchase_commander_promotion(CommanderSnapshot &commander, int &medals, CommanderPromotion promotion);
// Regroup transfers discounted lifetime experience, without item/skill XP
// multipliers, and the donor's active regroup skills. Neither input is mutated.
CommanderSnapshot regrouped_commander(const CommanderSnapshot &recipient, const CommanderSnapshot &donor,
                                      const CombatDefinitions &definitions);
bool award_commander_rank(CommanderSnapshot &commander, const CombatDefinitions &definitions, int amount);
bool award_commander_nobility(CommanderSnapshot &commander, const CombatDefinitions &definitions, int amount);
// Active attacker only, after ordinary veteran experience. Returns whether the
// rank changed; the original immediately rescales current/max strength here.
bool credit_commander_attack(CombatUnitSnapshot &unit, const CombatDefinitions &definitions, int damage, int mode);
void credit_commander_kill(CombatUnitSnapshot *unit, const CombatDefinitions &definitions, int value, int mode);
void credit_commander_capture(CombatUnitSnapshot &unit, const CombatDefinitions &definitions,
                              const ConstructionSnapshot &building, int mode);
} // namespace ew4::rules
