#pragma once

#include "rules/ai_tactics.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/theater_belief.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ew4::rules {

// Paper #6 — Moraes & Lelis (AAAI 2018): Asymmetric Action Abstractions (A3N).
enum class UnitAbstractionTier : std::uint8_t {
    routine = 0, // criticality < 20: bypassed with zero OEP work
    active = 1,  // 20 <= criticality < 50: compact 4-action helper portfolio
    pivotal = 2  // criticality >= 50 (top <= 8 per cluster): full 12-action portfolio
};

struct UnitTierClassification {
    int tile = -1;
    std::uint64_t identity = 0; // Diagnostic metadata only (never fed to OEP PRNG)
    int criticality = 0;
    UnitAbstractionTier tier = UnitAbstractionTier::routine;
    bool amphibious_coupled = false;
    bool can_move = false;
    bool can_attack = false;
    bool is_garrison_reserved = false;
    bool operator==(const UnitTierClassification&) const = default;
};

struct OepClusterConfig {
    int population_size = 12;         // Paper #4: P = 12 genomes
    int generations = 5;              // Paper #4: G = 5 generations
    int elite_count = 4;              // Truncation elitism E = 4 (50% tournament survival, 8 offspring/gen)
    int max_pivotal_per_cluster = 8;  // Paper #6: capped at top 8 pivotal units per local cluster
    int max_cluster_units = 8;        // Stack-allocated L1-resident friendly capacity
    int max_cluster_enemies = 12;     // Stack-allocated L1-resident hostile capacity
    int max_pivotal_actions = 12;     // Rich action portfolio cap for Pivotal units
    int max_active_actions = 4;       // Compact helper portfolio cap for Active units
    int ply2_elite_count = 4;         // Paper #5: top K_elite = 4 unique elites get Ply-2 + Ply-3 evaluation
    int ply2_mid_gen = 2;             // Mid-evolution Ply-2 feedback generation
    int ply2_mid_elite_count = 2;     // Top 2 unique elites evaluated at Gen 2
};

struct OepClusterDiagnostics {
    bool ran_oep = false;
    bool bypassed_as_routine = false;
    bool used_flexible_horizon = false;
    bool used_ply3_continuation = false;
    bool used_asymmetric_abstraction = false;
    bool amphibious_cluster = false;
    int anchor_tile = -1;
    int pivotal_units = 0;
    int active_units = 0;
    int routine_units = 0;
    int cluster_friendly_count = 0;
    int cluster_enemy_count = 0;
    int cluster_tile_count = 0;
    int total_ply1_evals = 0;
    int ply1_replays = 0;
    int reused_ply1 = 0, reused_horizons = 0;
    int total_ply2_evals = 0;
    int total_ply3_evals = 0;
    int baseline_score = 0;
    int best_ply1_score = 0;
    int best_ply2_delta = 0;
    int best_ply3_gain = 0;
    int best_total_score = 0;
    std::int64_t earlier_rank = 0, finalist_rank = 0, selected_rank = 0;
    int wavefront_builds = 0, surge_seeds = 0;
    std::int64_t potential_numerator = 0;
    int chosen_lead_tile = -1;
    int chosen_action_count = 0;
    std::uint64_t seed_hash = 0;
    int deferred_evals = 0; // subset of replays after the original comparison
    bool operator==(const OepClusterDiagnostics&) const = default;
};

// Paper #6: Partition all ready `commands_unit(position, country, tile)` units into Pivotal / Active / Routine tiers.
// Strictly fog-safe: inspects hostile tiles ONLY through `is_tile_directly_visible` + `query_epistemic_tile`.
// Zero RNG mutation.
std::vector<UnitTierClassification> classify_unit_tiers(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    int country,
    AiSearchBounds bounds,
    const FrontOrder* order = nullptr,
    std::span<const std::uint8_t> visible = {},
    const TheaterBeliefState* belief = nullptr);

// Papers #4 (OEP), #5 (Flexible 2-Turn Horizon EMCTS), and #6 (A3N Asymmetric Action Abstractions):
// Optimizes joint multi-unit action sequences and execution permutations on an L1-resident stack-allocated
// local cluster simulator. Returns the first executable `AiPlan` in the optimal joint sequence (which may
// override `territory_order` to fire breach artillery, flankers, chokepoint unblockers, or escort warships first).
// Returns std::nullopt when disabled by ablation, when the lead unit is Routine under A3N, or when no
// coupled tactical engagement exists (caller safely falls back to `plan_ai_engagement`).
// Strictly deterministic, zero RNG mutation, strictly fog-safe, and sovereignty-safe (`commands_unit`).
std::optional<AiPlan> plan_oep_tactical_action(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    const BattleRulesContext& battle,
    int country,
    AiSearchBounds bounds,
    const AiUnitRequest& lead_request,
    const FrontOrder* order = nullptr,
    std::span<const std::uint8_t> visible = {},
    const TheaterBeliefState* belief = nullptr,
    OepClusterDiagnostics* diagnostics = nullptr,
    const OepClusterConfig& config = {});

} // namespace ew4::rules
