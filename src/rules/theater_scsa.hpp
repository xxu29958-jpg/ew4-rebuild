#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/calibrated_combat_model.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_reachability.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace ew4::rules {

// SCSA (IEEE CoG 2024) fast O(1) sub-front geographic & maneuver profile.
// STRICT FOG-OF-WAR INVARIANT: every hostile unit or hostile installation read must check visible[tile] > 0.
struct TerrainGeometryProfile {
    bool operator==(const TerrainGeometryProfile&) const = default;
    int corridor_chokepoint_score = 0;    // [0, 100]: unbridged rivers, rough/mountain, chokepoint_value, visible intact trenches
    int approach_width = 0;               // [0, 6]: passable dry-land attack hexes around primary objective
    int strategic_depth_hexes = 0;        // [0, 12]: true rearward depth requiring dist(fb, foe) > dist(key_city, foe)
    int fallback_corridor_width = 0;      // [0, 6]: passable rearward exit hexes away from foe centroid
    int coastal_exposure_pct = 0;         // [0, 100]: coastal/sea adjacency & naval vulnerability
    int flank_exposure_pct = 0;           // [0, 100]: azimuthal 6-direction dispersion + double-envelopment + split exposure
    int target_fort_level = 0;            // [0, 6]: construction level of objective (or defended key city)
    int target_fort_durability_pct = 100; // [0, 100]: durability (100 prior if unobserved enemy construction)
    int friendly_entrenchment_pct = 0;    // [0, 100]: friendly intact trenches / forts / city fortifications
    int depth_fallback_tile = -1;         // Verified true rearward fallback tile (-1 if no rearward depth)
};

// SCSA combined-arms force composition profile (strictly fog-safe for hostile side).
struct CombinedArmsProfile {
    bool operator==(const CombinedArmsProfile&) const = default;
    int inf_strength = 0;
    int cav_strength = 0;
    int art_strength = 0;
    int navy_strength = 0;
    int fort_strength = 0;
    int siege_power = 0;            // Artillery + ordnance siege bonus + coastal naval fire support
    int avg_health_permille = 1000; // Weighted average strength / maximum_strength in [100, 1000]
    int unit_count = 0;

    int total_land_strength() const noexcept {
        const std::int64_t sum = static_cast<std::int64_t>(std::max(0, inf_strength)) +
                                 static_cast<std::int64_t>(std::max(0, cav_strength)) +
                                 static_cast<std::int64_t>(std::max(0, art_strength));
        return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
    }
    int total_strength() const noexcept {
        const std::int64_t sum = static_cast<std::int64_t>(std::max(0, inf_strength)) +
                                 static_cast<std::int64_t>(std::max(0, cav_strength)) +
                                 static_cast<std::int64_t>(std::max(0, art_strength)) +
                                 static_cast<std::int64_t>(std::max(0, navy_strength)) +
                                 static_cast<std::int64_t>(std::max(0, fort_strength));
        return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
    }
    float combined_arms_balance() const noexcept;
};

// SCSA bounded disjoint sub-front inside a Voronoi command sector (hard cap K_max = 2, diameter Delta_max = 8).
struct AbstractSubFront {
    bool operator==(const AbstractSubFront&) const = default;
    int subfront_index = 0;
    int anchor_tile = -1;
    int key_city_tile = -1;
    int best_defend_city = -1;
    int target_tile = -1;
    int land_component = -1;
    int own_strength = 0;
    int own_units = 0;
    int enemy_strength = 0;
    int observed_enemy_strength = 0;
    int enemy_units = 0;
    int allied_strength = 0;
    int supply_health = 100;
    int intel_confidence = 100;
    int urgency = 0;
    int best_target_distance = 4;
    int key_city_value = 0;
    int attack_target_value = 0;
    bool city_threatened = false;
    FrontMission suggested_mission = FrontMission::defend;
    CombinedArmsProfile own_arms{};
    CombinedArmsProfile enemy_arms{};
    CombinedArmsProfile observed_enemy_arms{};
    std::int64_t observed_enemy_hp_sum = 0;
    std::int64_t observed_enemy_max_hp_sum = 0;
    TerrainGeometryProfile geometry{};
    // The strongest local formation used for the initial corridor can
    // differ from the administrative anchor. Keep the actual origin.
    int approach_origin = -1;
};

// Observation from the live SCSA pipeline. Only a sample on the chosen primary axis
// receives a counterfactual mission. Keep the original indices even if one axis is absent.
struct SubFrontFeatureSample {
    int sector = -1;
    int primary_subfront = -1;
    int subfront_index = 0;
    int own_strength = 0;
    int enemy_strength = 0;
    int target_tile = -1;
    int key_city_tile = -1;
    bool city_threatened = false;
    bool target_was_hostile_city = false;
    int initial_target_owner = -1;
    bool target_was_hostile_unit = false;
    FrontMission mission = FrontMission::defend;
    CombatFeatureVector features{};
    float lanch_p_cap = 0.05f;
    float lanch_p_hold = 0.50f;
    float lanch_own_loss = 0.05f;
    float lanch_foe_loss = 0.05f;
    std::vector<std::pair<std::uint64_t, int>> own_units{};
    std::vector<std::pair<std::uint64_t, int>> enemy_units{};
    int initial_owned_cities = 0;
    int depth_fallback_tile = -1;
};

struct ScsaOwnUnit {
    int tile = -1;
    int sector = -1;
    std::uint64_t identity = 0;
    int strength = 0;
    int max_strength = 0;
    ArmyCategory category = ArmyCategory::infantry;
    OrdnanceId equipment = OrdnanceId::none;
    bool isolated = false;
    bool transported = false;
};

struct ScsaEnemyUnit {
    int tile = -1;
    int sector = -1;
    std::uint64_t identity = 0;
    int strength = 0;
    int max_strength = 0;
    ArmyCategory category = ArmyCategory::infantry;
    bool directly_visible = true;
    bool transported = false;
};

struct ScsaFriendlyCity {
    int tile = -1;
    int sector = -1;
    int value = 0;
    int nearby_enemy = 0;
    bool threatened = false;
};

struct ScsaTargetSite {
    int tile = -1;
    int value = 0;
    int score = 0;
    int unobserved_prior = 0;
    int min_d = 4;
};

struct ScsaSectorInput {
    int sector = -1;
    int intel_confidence = 100;
    bool player_owned = false;
    bool has_interrupted_link = false;
    int interrupted_link_tile = -1;
    bool national_shortage = false;
};

struct ScsaAlliedUnit {
    int tile = -1;
    int strength = 0;
    ArmyCategory category = ArmyCategory::infantry;
    bool transported = false;
};

struct ScsaPartitionResult {
    int subfront_count = 1;
    int primary_subfront = 0;
    bool filtered_disconnected_enemy = false;
    // Fixed by the accepted partition, before changing the primary axis.
    int interrupted_link_front = -1;
    std::array<AbstractSubFront, 2> subfronts{};
    std::array<int, 2> isolated_units{0, 0};
    std::array<int, 2> owned_cities{0, 0};
    std::array<int, 2> target_unobserved_prior{0, 0};
    std::array<std::vector<std::pair<std::uint64_t, int>>, 2> own_unit_ids{};
    std::array<std::vector<std::pair<std::uint64_t, int>>, 2> visible_enemy_ids{};
};

struct LanchesterBaselinePred {
    float p_cap = 0.05f;
    float p_hold = 0.50f;
    float own_loss = 0.05f;
    float foe_loss = 0.05f;
};

void add_unit_to_arms(CombinedArmsProfile& arms, std::int64_t& hp_sum, std::int64_t& max_hp_sum, ArmyCategory cat,
                      int strength, int max_strength, OrdnanceId equip) noexcept;
void adjust_arms_for_reserve(CombinedArmsProfile& arms, ArmyCategory cat, int delta_strength) noexcept;
void finalize_arms_health(CombinedArmsProfile& arms, std::int64_t hp_sum, std::int64_t max_hp_sum) noexcept;

// Computes dry-land connected component IDs (`terrain_id != 1`, `-1` for sea/inactive) in O(|V|).
std::vector<int> compute_dry_land_components(const CombatSnapshot& board);

// Sea topology summary: `comp` stores symmetric navigable sea component IDs (`-1` for dry/inactive),
// and `has_asymmetric` records whether any adjacent active water pair has asymmetric `sea_blocked_edges`
// (in which case directed reachability queries follow `movement.cpp`'s destination entry-bit rule).
struct SeaTopology {
    std::vector<int> comp{};
    bool has_asymmetric = false;
};

// Computes navigable sea topology in O(|V|).
SeaTopology compute_sea_topology(const CombatSnapshot& board);

// Computes navigable sea connected component IDs (`terrain_id == 1`, respecting `sea_blocked_edges`,
// `-1` for dry/inactive) in O(|V|).
std::vector<int> compute_sea_components(const CombatSnapshot& board);

// Returns true iff any active sea tile with component `target_sea_comp` lies within hex distance
// `[min_range, max_range]` of `target_tile` (clamped safely to board span).
bool sea_component_within_range(const CombatSnapshot& board, const std::vector<int>& sea_comp, int target_tile,
                                int target_sea_comp, int min_range, int max_range) noexcept;

// Directed sea reachability matching `movement.cpp`'s destination entry-bit rule:
// O(1) via `topo.comp` when `!topo.has_asymmetric`; exact directed BFS along legal sea entries otherwise.
bool sea_can_reach_tile(const CombatSnapshot& board, const SeaTopology& topo, int src_sea, int dst_sea);

// Directed sea bombardment reachability: returns true iff a ship on `src_sea` can reach an active sea tile
// along legal `movement.cpp` directed sea entries within hex distance `[min_range, max_range]` of `target_tile`.
bool sea_can_reach_within_range(const CombatSnapshot& board, const SeaTopology& topo, int src_sea, int target_tile,
                                int min_range, int max_range);

// Multi-source directed sea reachability from `src_sea_tiles` to any tile in `dst_sea_tiles`.
bool sea_sources_can_reach_any(const CombatSnapshot& board, const SeaTopology& topo,
                               const std::vector<int>& src_sea_tiles, const std::vector<int>& dst_sea_tiles);

void compute_subfront_terrain_geometry(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                       const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp,
                                       const std::vector<ScsaFriendlyCity>& sector_cities,
                                       const std::vector<int>& visible_foe_tiles,
                                       const std::vector<int>& contact_foe_tiles, int own_anchor, int foe_anchor,
                                       int subfront_count, int isolated_units, AbstractSubFront& sf);

ScsaPartitionResult partition_sector_scsa_subfronts(
    const CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
    const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp, const ScsaSectorInput& sector_in,
    const std::vector<ScsaOwnUnit>& sec_own_units, const std::vector<ScsaFriendlyCity>& sec_cities,
    const std::vector<ScsaEnemyUnit>& sec_enemies, const std::vector<ScsaTargetSite>& sec_targets,
    const std::vector<ScsaAlliedUnit>& sec_allies,
    theater_search::ReachabilityCache* routes = nullptr,
    const SeaTopology* sea_topo = nullptr);

// Builds the exact 26-feature vector for a sub-front under a specific mission (shared by live search and harvester).
CombatFeatureVector build_subfront_combat_features(const AbstractSubFront& sf, FrontMission mission,
                                                   int commander_attack_mod, int commander_defense_mod,
                                                   int march_turns, bool supply_cut, int isolated_units,
                                                   int subfront_count, int secondary_enemy_pressure,
                                                   int prior_foe_unobserved = 0) noexcept;

LanchesterBaselinePred compute_legacy_lanchester_pred(const AbstractSubFront& sf, FrontMission mission,
                                                      int prior_foe, int march_turns,
                                                      bool pure_naval_vs_land) noexcept;

} // namespace ew4::rules
