#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/combat_inputs.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <unordered_map>
#include <vector>

namespace ew4::rules {

// Strict two-tier epistemic boundary: the ONLY gate permitting live `tile.unit`
// or `tile.guest_country` reads for hostile/non-allied tiles in theater mode.
inline bool is_tile_directly_visible(const CombatSnapshot& board,
                                     std::span<const std::uint8_t> visible,
                                     int tile) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return false;
    if (!board.city_industry) return true;
    return static_cast<std::size_t>(tile) < visible.size() && visible[static_cast<std::size_t>(tile)] > 0;
}

// Shared visibility computation across National, Theater, and Tactical layers.
std::vector<std::uint8_t> compute_theater_visibility(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                     int country);

// Static public-map epistemic garrison prior for unobserved hostile settlements.
int epistemic_unobserved_site_threat(const CombatTileSnapshot& tile);
// For a tile already known to be outside the observer's direct visibility.
int unobserved_hostile_site_prior(const CombatSnapshot& board, int country, const CombatTileSnapshot& tile);

// Hostetler, Dereszynski, Dietterich & Fern (UAI 2012): 5-state sector strategic posture DBN.
enum class EnemyPosture : std::uint8_t {
    massing_offense = 0,
    defensive_consolidation = 1,
    amphibious_staging = 2,
    withdrawal = 3,
    dormant = 4,
    count = 5
};

const char* enemy_posture_name(EnemyPosture posture);

struct ContactTileMass {
    int tile = -1;
    int sector = -1;
    int prob_permille = 0; // Posterior P(L_{c,t} = tile | O_{1:t}) * 1000
    int turn_distance = 0; // Public-terrain shortest-path turns from last_tile
    bool operator==(const ContactTileMass&) const = default;
};

struct PropagatedContact {
    std::uint64_t identity = 0;
    int owner = -1;
    int last_tile = -1;
    int raw_strength = 0;
    int discounted_strength = 0;      // raw_strength * 0.92^age (gentle attrition)
    int age_rounds = 1;
    ArmyCategory inferred_category = ArmyCategory::infantry;
    int inferred_movement = 6;
    int min_range = -1; // -1 = unknown (legacy contact); >=0 = observed minimum_range
    int max_range = -1; // -1 = unknown (legacy contact); >=0 = observed maximum_range
    bool is_sea_domain = false;
    bool transported = false;
    int present_prob_permille = 1000; // 1000 - P(absent | O_{1:t}) * 1000
    int map_tile = -1;                // argmax unseen tile
    int map_sector = -1;
    std::vector<ContactTileMass> distribution{}; // Sparse top-K unseen support (K <= 32, renormalized)
    bool operator==(const PropagatedContact&) const = default;
};

struct TileBelief {
    int expected_strength = 0;       // Sum_c P(c at tile) * discounted_strength_c
    int max_contact_strength = 0;
    int presence_prob_permille = 0;  // 1 - prod_c (1 - p_{c,tile}), in [0, 1000]
    int entropy_milli = 0;           // Binary Shannon entropy H(p) * 1000, in [0, 1000]
    int dominant_owner = -1;
    ArmyCategory dominant_category = ArmyCategory::infantry;
    int min_range = -1;
    int max_range = -1;
    bool is_sea_domain = false;
    bool transported = false;
    bool operator==(const TileBelief&) const = default;
};

struct SectorPostureBelief {
    std::array<int, 5> prob_permille{200, 200, 180, 170, 250}; // Sums to 1000
    EnemyPosture map_posture = EnemyPosture::dormant;
    int entropy_milli = 0; // Normalized [0, 1000]
    bool operator==(const SectorPostureBelief&) const = default;
};

struct SectorBelief {
    int sector = -1;
    int expected_hidden_strength = 0;     // Tracked formations plus previously unseen mobile reserves
    int untracked_mobile_strength = 0;    // National force prior for previously unseen formations
    int stddev_hidden_strength = 0;       // sqrt(sum_c p_{c,s}*(1-p_{c,s})*s_c^2 + site_var)
    int upper_90_hidden_strength = 0;     // expected + 1.28 * stddev
    int unobserved_site_strength = 0;     // Unobserved hostile settlement garrison priors
    int contact_count_expected_milli = 0; // sum_c p_{c,s} * 1000
    int recon_uncertainty = 0;            // [0, 1000] combined fog + contact entropy + posture entropy
    SectorPostureBelief posture{};
    bool operator==(const SectorBelief&) const = default;
};

struct EpistemicTileView {
    bool directly_visible = false;
    bool has_hostile_unit = false;
    int owner = -1;
    int strength = 0;
    int effective_strength = 0;
    ArmyCategory category = ArmyCategory::infantry;
    int min_range = 1;
    int max_range = 1;
    bool transported = false;
    bool has_commander_objective = false;
    int presence_prob_permille = 0;
    int unobserved_site_prior = 0;
    bool operator==(const EpistemicTileView&) const = default;
};

// Hagelbäck & Johansson (IEEE CIG 2008): coarse 4x4 exploration potential block.
struct ReconBlock {
    int block_x = 0;
    int block_y = 0;
    int center_tile = -1;
    int sector = -1;
    int unknown_tiles = 0;         // Out of 4x4 = 16
    int exploration_potential = 0; // [0, 40]
    bool operator==(const ReconBlock&) const = default;
};

enum class NationalStrategy { main_push, defensive_consolidation, maritime_projection, general_redeployment };

struct StrategicHypothesis {
    NationalStrategy strategy{};
    int push_sector = -1;
    double probability = 0;
    bool operator==(const StrategicHypothesis&) const = default;
};

struct NationalFrontBelief {
    int sector = -1;
    // Conditional remaining mobile strength out of sight, indexed by national hypothesis.
    std::array<double, 6> hidden_strength{};
    std::array<double, 6> allocation{};
    double marginal_allocation = 0;
    int unseen_anchor = -1;
    std::vector<int> unseen_sites{};
    bool operator==(const NationalFrontBelief&) const = default;
};

struct NationalStrategyBelief {
    int owner = -1;
    std::vector<StrategicHypothesis> hypotheses{};
    std::map<int, NationalFrontBelief> fronts{};
    bool operator==(const NationalStrategyBelief&) const = default;
};

struct TheaterBeliefState {
    int country = -1;
    int round = 0;
    std::uint64_t info_set_hash = 0; // Full observation fingerprint for commit checks.
    std::uint64_t enemy_sample_seed = 0; // Shared opponent draws only. Never validate or cache with this key.
    std::map<int, NationalStrategyBelief> hostile_strategies{};
    std::vector<PropagatedContact> vanished_contacts{};
    std::unordered_map<int, TileBelief> tile_beliefs{}; // Sparse: only unseen tiles with prob > 0
    std::vector<SectorBelief> sector_beliefs{};
    std::vector<ReconBlock> hot_recon_blocks{};         // Frontier blocks with exploration_potential > 0
    int recon_blocks_w = 0;
    int recon_blocks_h = 0;
    std::vector<std::uint8_t> recon_block_potential{};  // Flat lookup table [by * recon_blocks_w + bx]
    std::map<std::uint64_t, TheaterContact> updated_contacts{};
    std::map<std::int32_t, std::array<std::int16_t, 5>> updated_sector_posture_priors{};
};

// Deterministic SplitMix64 information-set hash over strictly public + directly visible + remembered-contact state.
// Never mutates BattleRandom / PlatformRandom / StrategyRandom and never reads hidden tiles.
std::uint64_t compute_info_set_hash(const CombatSnapshot& board, int country, int round,
                                    std::span<const std::uint8_t> visible,
                                    const std::map<std::uint64_t, TheaterContact>& contacts, bool omit_ids = false);

// Pure functional DBN belief propagation (strictly fog-safe; zero RNG mutation).
TheaterBeliefState build_theater_belief_state(const CombatSnapshot& board,
                                              const CombatDefinitions& defs,
                                              const BattleRulesContext& battle,
                                              int country,
                                              std::span<const std::uint8_t> visible);

// Fog-safe tile inspection: reads live unit ONLY if directly visible; otherwise returns DBN/contact belief.
EpistemicTileView query_epistemic_tile(const CombatSnapshot& board,
                                       const CombatDefinitions& defs,
                                       int country,
                                       std::span<const std::uint8_t> visible,
                                       const TheaterBeliefState* belief,
                                       int tile,
                                       int current_round = -1);

// O(1) incremental frontier exploration value for active scout moves (Hagelbäck & Johansson 2008).
int compute_scout_recon_delta(const CombatSnapshot& board,
                              std::span<const std::uint8_t> visible,
                              const TheaterBeliefState& belief,
                              int source,
                              int landing,
                              int sight_radius);

} // namespace ew4::rules
