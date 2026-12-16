#pragma once
#include "rules/theater_ismcts.hpp"
#include "search/adversary.hpp"
#include <array>
#include <compare>
#include <span>

namespace ew4::algorithms { class OrderedTerms; }

namespace ew4::rules::theater_search {
constexpr std::uint64_t kSyntheticGhostBit = (std::uint64_t{1} << 62);
struct SimSubFront {
    bool operator==(const SimSubFront&) const = default;
    AbstractSubFront state{};
    int initial_own_strength = 0;
    int initial_enemy_strength = 0;
    int pre_reaction_own_strength = 0;
    int initial_supply_health = 100;
    int isolated_units = 0;
    int target_unobserved_prior = 0;
    int commander_attack_mod = 0;
    int commander_defense_mod = 0;
    std::int64_t enemy_hp_sum = 0;
    std::int64_t enemy_max_hp_sum = 0;
    FrontMission mission = FrontMission::defend;
    float p_front_hold = 1.0f;
    float p_siege_capture = 0.0f;
    float predictive_sigma = 0.05f;
    float advance_momentum_f = 0.0f;
    bool supply_cut = false;
    bool key_city_held = false;
    bool target_captured = false;
    bool single_transfer = false; // The label is one change of site owner at the common horizon.
};

struct AbstractSectorState {
    bool operator==(const AbstractSectorState&) const = default;
    CoalitionObjective coalition{};
    int coalition_reserve_strength = 0;
    const SectorCommanderInfluence *commander =
        nullptr; // Borrowed from the immutable sector input throughout this search.
    // Borrowed from the immutable sector input, as for commander.
    struct Roster {
        std::span<const ScsaOwnUnit> units;
        bool operator==(const Roster& b) const {
            return units.data() == b.units.data() && units.size() == b.units.size();
        }
    } local_roster{};
    void bind_leaders(const SectorLeaders& leads) noexcept {
        lead_own_unit_id = leads.field.id;
        lead_own_tile = leads.field.tile;
        lead_own_movement = leads.field.movement;
        land_lead_unit_id = leads.land.id;
        land_lead_tile = leads.land.tile;
        land_lead_movement = leads.land.movement;
    }

    // Same lifetime as commander. SCSA assigns units before choosing its final anchors.
    const decltype(SectorData::subfront_own_unit_ids)* own_fronts = nullptr;
    int lead_enemy_strength = 0;
    int sector = -1;
    int own_strength = 0;
    // Opening capacity after travel discounts. Does not estimate which
    // particular formations survive a subsequent aggregate loss.
    int land_own_strength = 0;
    int initial_own_strength = 0;
    int pre_reaction_own_strength = 0;
    int enemy_strength = 0;
    int land_enemy_strength = 0;
    int allied_strength = 0;
    int supply_health = 100;
    int initial_supply_health = 100;
    int intel_confidence = 100;
    int key_city_value = 0;
    int key_city_defense_permille = 1000;
    int defend_value = 0;
    int attack_target_value = 0;
    int best_attack_target = -1;
    int best_target_distance = 4;
    int target_unobserved_prior = 0;
    int depth_fallback_value = 0;
    int depth_fallback_tile = -1;
    int interrupted_link_tile = -1;
    int interrupted_link_front = -1;
    int link_front() const noexcept {
        const int n = std::clamp(subfront_count, 1, 2);
        if (interrupted_link_tile >= 0 && interrupted_link_front >= 0 && interrupted_link_front < n)
            return interrupted_link_front;
        return std::clamp(primary_subfront, 0, n - 1);
    }
    int uncommitted_reserve_strength = 0;
    std::uint64_t best_uncommitted_unit_id = 0;
    int best_uncommitted_tile = -1;
    int best_uncommitted_movement = 2;
    std::uint64_t lead_own_unit_id = 0;
    int lead_own_tile = -1;
    int lead_own_movement = 2;
    std::uint64_t land_lead_unit_id = 0;
    int land_lead_tile = -1;
    int land_lead_movement = 2;
    std::uint64_t lead_enemy_unit_id = 0;
    int lead_enemy_tile = -1;
    int lead_enemy_front = -1;
    int lead_enemy_movement = 2;
    std::vector<SectorActor> visible_enemies{};
    std::vector<SectorActor> uncommitted_reserves{};
    int committed_in_strength = 0;
    int home_thinned_amount = 0;
    int approaching_strength = 0;
    ApproachSite approach_site{};
    int relief_strength = 0;
    int min_reserve_eta = 99;
    int commander_attack_mod = 0;
    int commander_defense_mod = 0;
    int target_tile = -1;
    int key_city_tile = -1;
    FrontMission mission = FrontMission::defend;
    FrontMission suggested_mission = FrontMission::defend;
    bool player_owned = false;
    bool has_naval_force = false;
    bool key_city_held = false;
    bool city_threatened = false;
    bool initial_key_city_held = false;
    bool target_captured = false;
    bool supply_cut = false;
    bool national_shortage = false;
    int advance_momentum = 0;
    // The primary order has already paid for its movement estimate. Reactions
    // change force and pressure, not the age or distance of the same order.
    int order_march_turns = 0;
    bool order_stalled = false;
    bool order_naval_barrier = false;
    // Frozen at the decision, before replacement by any sampled contacts.
    int home_threat_at_order = 0;
    std::array<int, 2> local_funds{}; // Available money and industry from this decision's sector summary.
    // SCSA bounded sub-front simulation states (K_max = 2).
    int subfront_count = 1;
    int primary_subfront = 0;
    std::array<SimSubFront, 2> sim_subfronts{};
};

struct AbstractTheaterWorld {
    std::vector<AbstractSectorState> sectors;
    std::shared_ptr<const std::vector<int>> land_components{};
    int player_advance_pressure = 0;
    int command_coordination = 0;
    bool sampled = false;
    bool legacy_eval = false;
    bool use_bayesian_eval = true;

    AbstractSectorState *find(int sector) {
        for (auto &s : sectors) {
            if (s.sector == sector) return &s;
        }
        return nullptr;
    }
    const AbstractSectorState *find(int sector) const {
        for (const auto &s : sectors) {
            if (s.sector == sector) return &s;
        }
        return nullptr;
    }
};

struct ReachableActor {
    std::uint64_t id = 0;
    int tile = -1;
    int strength = 0;
    int eta = 99;
    bool is_virtual = false;
    int owner = -1;
    ArmyCategory category = ArmyCategory::infantry;
    int movement = 6;
    bool transported = false;
    int min_range = -1;
    int max_range = -1;
    int accounted_front = -1; // Carry the selected source, including a sampled contact.
};

struct SimulatedReaction {
    OpponentResponse response{};
    AbstractTheaterWorld world{};
    int post_reaction_eval = 0;
    ReachableActor actor{};
};

struct CounteractionOutcome {
    std::string kind = "none";
    AbstractTheaterWorld world{};
    int post_counter_eval = 0;
    std::uint64_t bound_unit_id = 0;
    int from_tile = -1;
    int to_tile = -1;
    int eta_rounds = 0;
    bool kept_world = false; // Issued only with the exact unchanged successor.
};

AbstractTheaterWorld build_initial_world(const CombatSnapshot &board, const CombatDefinitions &defs, int country,
                                         const std::vector<SectorData> &active_sectors,
                                         std::shared_ptr<const std::vector<int>> land_components = nullptr);

int resolve_subfront_for_tile(const CombatSnapshot &board, const AbstractTheaterWorld &world,
                              const AbstractSectorState &st, int tile) noexcept;

// Deduplicates root candidates strictly by all 10 TheaterDirective fields (feasible replaces infeasible duplicate).
std::vector<JointCandidate> deduplicate_root_candidates(std::vector<JointCandidate> proposals);

AbstractTheaterWorld build_observed_world(const AbstractTheaterWorld &initial,
                                          const std::vector<SectorData> &sectors);

AbstractTheaterWorld sample_belief_determinization(const CombatSnapshot &board, const TheaterBeliefState &belief,
                                                   const AbstractTheaterWorld &observed, int iteration);

// Compare validated orders for the enabled forward model within one decision.
// Equality never permits merging their identities or executable directives.
bool same_forward_orders(const AbstractTheaterWorld& initial, std::span<const TheaterDirective> a,
                         std::span<const TheaterDirective> b);

std::pair<AbstractTheaterWorld, int>
simulate_friendly_action_on_world(const CombatSnapshot &board, const CombatDefinitions &defs, int battle_round,
                                  int country, const std::vector<std::uint8_t> &visible,
                                  const AbstractTheaterWorld &base_world, const std::vector<ReserveUnit> &reserve_pool,
                                  const std::map<std::uint64_t, ReserveUnit> &by_id, ReachabilityCache &reach_cache,
                                  const JointSearchConfig &config, const std::vector<TheaterDirective> &directives,
                                  int &switch_penalty,
                                  std::vector<std::string> &commander_notes, algorithms::OrderedTerms* tape = nullptr);

// Only the adapter may carry a paid miss forward on the same path,
// with identical decision view, routing rules and ordered actor roster.
using EnemySelections = search::EmptySelections<8, 3>;
bool same_response_roster(const AbstractTheaterWorld& a, const AbstractTheaterWorld& b);

// Scoped to one TheaterModel. The routes bind an immutable board, rule
// definitions, visibility and horizon. No sample, response or score is shared.
struct ResponseFailures {
    struct Request {
        int from, to;
        bool projected = false;
        int owner = -1;
        ArmyCategory category = ArmyCategory::infantry;
        int movement = 0;
        bool transported = false, attack_only = false;
        int min_range = -1, max_range = -1;
        auto operator<=>(const Request&) const = default;
    };
    const ReachabilityCache& routes;
    int country;
    search::EmptyRequestSets<std::array<int, 3>, Request> paid{};
};

class LocalReplies;
class SharedReactions;

std::vector<SimulatedReaction>
enumerate_and_simulate_opponent_reactions(const CombatSnapshot &board, const CombatDefinitions &defs, int country,
                                          ReachabilityCache &reach_cache, const AbstractTheaterWorld &post_action,
                                          int post_action_eval, const CombatCountrySnapshot &nation,
                                          const JointSearchConfig &config, int &nodes_evaluated,
                                          bool *budget_truncated = nullptr, EnemySelections *record = nullptr,
                                          const EnemySelections *inherited = nullptr, ResponseFailures *failures = nullptr,
                                          int *avoided = nullptr, LocalReplies *parts = nullptr,
                                          SharedReactions *shared = nullptr);

CounteractionOutcome simulate_best_friendly_counteraction(const CombatSnapshot &board, const CombatDefinitions &defs,
                                                          int country, ReachabilityCache &reach_cache,
                                                          const SimulatedReaction &reaction,
                                                          const CombatCountrySnapshot &nation,
                                                          const JointSearchConfig &config, int &nodes_evaluated,
                                                          std::vector<CounteractionOutcome> *alternatives = nullptr,
                                                          bool *budget_truncated = nullptr);

} // namespace ew4::rules::theater_search
