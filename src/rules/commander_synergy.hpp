#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/combat_inputs.hpp"

#include <string>
#include <vector>

namespace ew4::rules {

// Separate non-merged components feeding theater-level commander synergy (§7.1-§7.4, R16-R17).
struct SectorCommanderInfluence {
    int lead_commander_id = -1;
    CommanderTraits traits{};
    int nobility_weight = 0;      // Rank/title authorization & coordination reach (0..18).
    int experience_stability = 0; // Veteran composure reducing thrash/panic (0..18).
    int command_alignment = 0;    // Combat/mobility specialization shaping advance vs hold (-12..+18).
    int merit_recognition = 0;    // Earned ledger recognition bonus (0..16).
    std::string attribution_summary{};
};

// Resolves explicit override traits on a commander or deterministically derives them from ability/skill profile.
[[nodiscard]] CommanderTraits resolve_commander_traits(const CombatDefinitions& defs,
                                                       const CommanderSnapshot& commander);
[[nodiscard]] int commander_experience_stability(const CommanderSnapshot& commander) noexcept;

// Computes distinct non-merged commander influences for a nation's sector.
[[nodiscard]] SectorCommanderInfluence evaluate_sector_commander_synergy(const CombatSnapshot& board,
                                                                         const CombatDefinitions& defs,
                                                                         int country, int sector);

// Records a verified battlefield/diplomatic merit event if fact_key is unique and anti-farming criteria pass.
bool record_war_merit(CombatSnapshot& board, MeritEntry entry);

// Evaluates merit_ledger + state facts and issues any newly qualified, strictly idempotent NationalHonorAwards.
std::vector<NationalHonorAward> evaluate_national_honors(CombatSnapshot& board, int country, int round);

// Settles the idempotent hegemony victory laurel ("orig_hegemony_laurel") and merit entry once upon victory.
bool settle_hegemony_achievement(CombatSnapshot& board, BattleRulesContext& battle);

} // namespace ew4::rules
