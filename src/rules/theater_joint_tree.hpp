#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/calibrated_combat_model.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_scsa.hpp"
#include "rules/theater_surge_types.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ew4::rules {

// Empirical initial calibration parameters for the joint theater coordinator
// (D022: tunable from headless experiments, never fixed product limits).
struct JointSearchConfig {
    int max_candidates = 8;
    int max_adversary_responses = 4;
    int max_node_budget = 96;
    int switch_hysteresis_base = 24;
    int reserve_reach_turns = 4;
    int min_canonical_root_visits = 0;
    bool staged_budget_allocator = false;
    bool staged_signature_diversity = false;
};

struct TheaterSummary {
    bool operator==(const TheaterSummary&) const = default;
    int sector = -1;
    int own_strength = 0;
    int own_units = 0;
    int enemy_threat = 0;
    int enemy_units = 0;
    int observed_enemy_units = 0;
    int estimated_enemy_threat = 0;
    int intel_confidence = 100;
    int key_city = -1;
    int target_tile = -1;
    FrontMission suggested_mission = FrontMission::advance;
    int urgency = 0;
    int supply_health = 100;
    int min_arrival_turns = 99;
    ResourceAmounts local_funds{};
    bool player_owned = false;
    int player_advance_pressure = 0;
    // SCSA bounded sub-front decomposition (K_max = 2).
    int subfront_count = 1;
    int primary_subfront = 0;
    std::array<AbstractSubFront, 2> subfronts{};
};

struct OpponentResponse {
    bool operator==(const OpponentResponse&) const = default;
    int target_sector = -1;
    int estimated_pressure = 0;
    int threatened_link = -1;
    std::string kind{};
    std::uint64_t actor_unit_id = 0;
    int from_tile = -1;
    int to_tile = -1;
    int eta_rounds = 1;
    std::vector<int> path{};
};

struct JointCandidate {
    bool operator==(const JointCandidate&) const = default;
    int id = 0;
    std::string label{};
    std::optional<SurgeIntent> surge{};
    std::vector<TheaterDirective> directives{};
    bool feasible = true;
    std::string infeasibility_reason{};
    int nodes_evaluated = 0;
    int root_visits = 0;
    int belief_draws = 0;
    int opponent_reply_coverage = 0;
    int panel_reply_cap = 0;
    int effective_visits = 0;
    int search_horizon = 0;
    int risk_support = 0;
    int allocator_stage_reached = 0;
    int base_score = 0;
    int adversary_penalty = 0;
    int counter_mitigation_bonus = 0;
    int switch_penalty = 0;
    int total_score = 0;
    OpponentResponse anticipated_counter{};
    std::vector<int> counter_mitigation_sectors{};
    std::string counteraction_kind{};
    std::uint64_t counter_unit_id = 0;
    int counter_from_tile = -1;
    int counter_to_tile = -1;
    int counter_eta_rounds = 0;
    std::vector<int> counter_path{};
    std::string execution_bindings{};
    int projected_cities_held_delta = 0;
    int projected_supply_delta = 0;
    std::string doctrine_tag{};
    std::string commander_attribution{};
    int expected_belief_score = 0;
    int worst_belief_score = 0;
    std::string binding_determinization{};
    // Provenance for scheduling only. Never part of a commitment or score.
    bool from_widening = false;
};

struct JointDecisionTrace {
    bool operator==(const JointDecisionTrace&) const = default;
    int country = -1;
    int round = 0;
    int nodes_evaluated = 0;
    bool fell_back_to_local = false;
    bool surge_considered = false, surge_admitted = false;
    std::string fallback_reason{};
    std::vector<TheaterSummary> summaries{};
    std::vector<JointCandidate> candidates{};
    int chosen_candidate_id = -1;
    std::map<std::uint64_t, TheaterContact> contacts{};
    std::map<std::int32_t, std::array<std::int16_t, 5>> sector_posture_priors{};
    std::uint64_t info_set_hash = 0;
    int determinizations_used = 1;
    int expanded_nodes = 0;
    int max_search_depth = 0;
    int ordinary_shortlist_count = 0;
    std::string adjudication_mode{};
    int adjudication_panel_draws = 0;
    int adjudication_panel_horizon = 0;
    int adjudication_panel_reply_cap = 0;
    int adjudication_finalists = 0;
    int screen_nodes_spent = 0;
    int contender_nodes_spent = 0;
    int final_nodes_spent = 0;

    const JointCandidate* chosen() const;
};

// Pure read-only national joint coordination evaluation over theater summaries
// (zero RNG consumption; never touches BattleRandom or PlatformRandom).
JointDecisionTrace evaluate_theater_joint_tree(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const JointSearchConfig& config = {});

// Pure read-only evaluation of an explicitly supplied candidate pool on the exact same fog-safe
// belief state and search allocator (for matched-pool, permutation, and extra-candidate controls).
JointDecisionTrace evaluate_theater_joint_candidates(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                     const BattleRulesContext& battle, int country,
                                                     std::vector<JointCandidate> candidates,
                                                     std::size_t canonical_count,
                                                     const JointSearchConfig& config = {});

// One synchronous, read-only decision. No mutable cache or borrowed state
// escapes the call. Each pool receives an independent search budget.
struct JointCandidatePool {
    std::vector<JointCandidate> roots;
    std::size_t canonical_count = 0;
};
struct JointEvaluationBatch {
    std::optional<JointDecisionTrace> generated;
    std::vector<JointDecisionTrace> supplied;
    int preparations = 0;
    int initial_world_builds = 0;
};
JointEvaluationBatch evaluate_theater_joint_batch(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                  const BattleRulesContext& battle, int country,
                                                  bool include_generated, std::vector<JointCandidatePool> pools,
                                                  const JointSearchConfig& config = {});

// Extracts exact fog-safe SCSA sub-front samples & Lanchester baselines for all active contested sub-fronts of `country`.
std::vector<SubFrontFeatureSample> extract_theater_combat_samples(
    const CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
    std::optional<FrontMission> override_mission = std::nullopt, int override_sector = -1);

// Optional AI requests valid only for the upcoming allocation, never part of the operational order.
std::map<int, ResourceAmounts> plan_theater_repair_floors(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                        const BattleRulesContext& battle, int country);

// Commits a selected `JointDecisionTrace` candidate (or safe local fallback) into `board.countries[country]`,
// updating observed contacts, DBN posture priors, theater directives, and national `front` order.
void commit_theater_joint_candidate(CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const JointDecisionTrace& trace,
                                    const JointCandidate* chosen_override = nullptr);

// Evaluates and writes selected theater directives into nation.theater_directives
// (falling back safely to review_front and preserving valid defending commitments on budget exhaustion).
JointDecisionTrace apply_theater_joint_plan(CombatSnapshot& board, const CombatDefinitions& defs,
                                            const BattleRulesContext& battle, int country,
                                            const JointSearchConfig& config = {});

// Single authoritative predicate for whether `unit` can legally execute a movement/occupation
// theater directive onto `target_tile` (firing range alone does not confer occupation eligibility).
bool unit_can_execute_directive(const CombatSnapshot& board, const CombatDefinitions& defs,
                                const CombatUnitSnapshot& unit, int target_tile);

// Single shared eligibility rule matching tactical movement legality (ai_tactics.cpp:71,
// ai_oep_scan.cpp:306, ai_oep_rollout.cpp:604): stationary garrisons (behavior outside 0..2,
// notably classic order 3) may hold an on-tile objective (unit_tile == target_tile), but cannot
// take an off-tile mobile reserve assignment that the tactical layer cannot move to execute.
bool unit_can_take_reserve_assignment(const CombatUnitSnapshot& unit, int unit_tile, int target_tile);

// City sovereignty is public. Only a directly seen garrison may override it.
enum class ObservedCityOwnership : std::uint8_t {
    non_city = 0,
    unknown = 1,
    friendly = 2,
    foreign = 3
};

enum class StaleObjectiveOwnershipStatus : std::uint8_t {
    valid = 0,
    stale_foreign_defend_city = 1,
    completed_friendly_advance_city = 2
};

ObservedCityOwnership classify_observed_city_ownership(const CombatSnapshot& board, int country,
                                                       std::span<const std::uint8_t> visible, int target);

// Single shared validation rule for consumed prior commitments and candidate feasibility:
// confirmed foreign ownership invalidates a stale defend-city assignment; confirmed friendly
// ownership marks an advance-city objective complete for existing reselection/refresh; unknown
// ownership, legitimate prior holds, counterattacks, and non-city missions remain `valid`.
StaleObjectiveOwnershipStatus validate_directive_objective_ownership(const CombatSnapshot& board, int country,
                                                                     std::span<const std::uint8_t> visible,
                                                                     FrontMission mission, int target);

// Resolves the active FrontOrder view governing `unit` under `nation.theater_directives`,
// honoring cross-theater reserve assignments before sector ownership.
std::optional<FrontOrder> directive_front_order(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                int country, const CombatUnitSnapshot& unit,
                                                const TheaterDirective** consumed = nullptr);

// For own units already selected by the tactical planner. A null directive checks all sectors.
// Raw membership remains available separately for strategic roster accounting.
bool has_tactical_reserve_assignment(const CombatSnapshot& board, const CombatDefinitions& defs,
                                     int country, int tile, const TheaterDirective* directive = nullptr);
bool unit_reserved_in_directives(const CombatCountrySnapshot& nation, std::uint64_t identity);
const char* theater_reserve_status(const TheaterDirective& directive, std::uint64_t identity, int tile);

// Legacy imperfect-information query compatibility wrappers (strictly fog-safe; prefer `theater_belief.hpp`).
bool is_enemy_unit_known_at(const CombatSnapshot& board, int country, const std::vector<std::uint8_t>& visible,
                            int tile);
int query_epistemic_enemy_unit_strength(const CombatSnapshot& board, int country,
                                        const std::vector<std::uint8_t>& visible, int tile, int current_round = -1);

} // namespace ew4::rules
