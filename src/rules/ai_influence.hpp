#pragma once

#include "rules/ai_tactics.hpp"
#include "rules/combat_inputs.hpp"

#include <optional>

namespace ew4::rules {

// Transparent combat forecast shared by tactical AI and Android pre-decision previews.
// Strictly deterministic: never mutates BattleRandom / PlatformRandom / StrategyRandom.
struct TacticalTargetForecast {
    int min_dealt = 0;
    int max_dealt = 0;
    int avg_dealt = 0;
    int avg_taken = 0;
    int kill_percent = 0;
    int trench_durability_drop = 0;
    int city_durability_drop = 0;
    int trench_defense_pct = 0;
    int city_defense_pct = 0;
    bool connected_line = false;
    bool flank_envelopment = false;
    int grade = 1; // 0 = favorable / decisive, 1 = contested / even, 2 = costly / unfavorable
    int lanchester_pct = 100; // Local Lanchester square-law concentration ratio (100 = 1.0x parity)
    bool breaches_tier = false; // True when predicted hit crosses 70% or 30% durability threshold
};

TacticalTargetForecast compute_tactical_forecast(const CombatSnapshot& position,
                                                 const CombatDefinitions& definitions,
                                                 int source, int target,
                                                 std::span<const std::uint8_t> visible = {},
                                                 const TileRelocation* reloc = nullptr);

// Spatial influence & QSR helpers (zero RNG, O(1) local neighborhood queries).
int envelopment_bonus(const CombatSnapshot& position, int country, int candidate_landing, int target_tile,
                      const TileRelocation* reloc = nullptr);
int trench_position_value(const CombatSnapshot& position, int country, int candidate_landing, ArmyCategory category);
int chokepoint_value(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile_id);
int artillery_screen_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                           int country, int landing, ArmyCategory category,
                           std::span<const std::uint8_t> visible = {},
                           const TileRelocation* reloc = nullptr);

struct TacticalHotspot {
    bool operator==(const TacticalHotspot&) const = default;
    int tile = -1;
    int kind = 0;      // 1 = frontline contact tension, 2 = contested QSR chokepoint
    int intensity = 0; // 0..100 salience
};

std::vector<TacticalHotspot> compute_tactical_hotspots(const CombatSnapshot& position,
                                                       const CombatDefinitions& definitions,
                                                       int perspective_country,
                                                       std::span<const std::uint8_t> visible = {});

// Predicts updated defense reduction on target_tile after an opening shot deals dealt_damage
// (breaks bunker/trench & city durability thresholds under dynamic_battlefield).
float target_defense_reduction_after_hit(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int opener_tile, int target_tile, ArmyCategory finisher_category,
                                         int dealt_damage, const TileRelocation* reloc = nullptr);

// Deterministic AI infrastructure planners gated behind dynamic_battlefield.
std::optional<AiPlan> plan_ai_repair(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     int country, AiSearchBounds bounds,
                                     std::span<const std::uint8_t> visible = {});
std::optional<AiPlan> plan_ai_fieldworks(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int country, AiSearchBounds bounds, int round,
                                         std::span<const std::uint8_t> visible = {});

} // namespace ew4::rules
