#pragma once

#include "rules/theater_joint_tree.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/ai_allegiance.hpp"

#include <algorithm>
#include <memory>

namespace ew4::rules::theater_search {
struct ReserveUnit {
    int tile = -1;
    std::uint64_t identity = 0;
    int home_sector = -1;
    ArmyCategory category = ArmyCategory::infantry;
    int strength = 0;
    int movement = 0;
    bool commander_attached = false;
    int score_weight = 0;
};

struct SectorActor {
    std::uint64_t id = 0;
    int tile = -1;
    int strength = 0;
    int movement = 2;
    bool is_navy = false;
    bool is_virtual = false;
    int owner = -1;
    ArmyCategory category = ArmyCategory::infantry;
    bool transported = false;
    int min_range = -1;
    int max_range = -1;
    int accounted_front = -1; // -1 unspecified, -2 excluded by SCSA
    bool operator==(const SectorActor&) const = default;
};

struct CoalitionObjective {
    bool operator==(const CoalitionObjective&) const = default;
    int target = -1;
    FrontMission mission = FrontMission::advance;
    int value = 0;
    std::uint64_t local_corps = 0;
    int local_strength = 0;
    bool naval = false;
};

// The same field and land eligibility and first-in-roster tie rule apply at
// preparation and after transfers. Inputs are already restricted to this
// country's own formations. No map scan or enemy information is needed.
struct SectorLeaders {
    struct Lead {
        std::uint64_t id = 0;
        int tile = -1;
        int movement = 2;
        int strength = 0;

        void consider(const ScsaOwnUnit& unit, int speed) {
            if (unit.strength > strength)
                *this = {unit.identity, unit.tile, std::max(1, speed), unit.strength};
        }
    };
    Lead field, land;

    void consider(const ScsaOwnUnit& unit, int speed) {
        if (unit.category != ArmyCategory::fort) field.consider(unit, speed);
        if (unit.transported || (unit.category != ArmyCategory::navy && unit.category != ArmyCategory::fort))
            land.consider(unit, speed);
    }
};

// A signal about a particular city survives a subsequent choice of
// another command anchor. It is not evidence about the new anchor.
struct ApproachSite {
    int tile = -1;
    int value = 0;
    bool operator==(const ApproachSite&) const = default;
};

struct SectorData {
    CoalitionObjective coalition{};
    SectorCommanderInfluence commander{};
    TheaterSummary summary{};
    int best_defend_city = -1;
    int defend_value = 0;
    int max_city_threat = 0;
    int approaching_strength = 0;
    ApproachSite approach_site{};
    int allied_nearby_strength = 0;
    int allied_sector_strength = 0;
    std::vector<std::pair<int, int>> scored_targets{};
    int best_attack_target = -1;
    int attack_value = 0;
    int best_target_distance = 4;
    int target_unobserved_prior = 0;

    // These are observations of one site. Replacing the destination without
    // its tuple would price a different march and a different information set.
    void select_attack(const ScsaTargetSite& site) noexcept {
        best_attack_target = site.tile;
        attack_value = site.value;
        best_target_distance = site.min_d;
        target_unobserved_prior = site.unobserved_prior;
    }
    int observed_enemy_strength = 0;
    int hidden_stddev = 0;
    int unobserved_site_strength = 0;
    int recon_uncertainty = 0;
    int primary_unobserved_site_tile = -1;
    SectorPostureBelief posture{};
    int isolated_units = 0;
    std::array<int, 2> subfront_isolated_units{0, 0};
    std::array<int, 2> subfront_owned_cities{0, 0};
    std::array<int, 2> subfront_target_unobserved_prior{0, 0};
    std::array<std::vector<std::pair<std::uint64_t, int>>, 2> subfront_own_unit_ids{};
    std::array<std::vector<std::pair<std::uint64_t, int>>, 2> subfront_visible_enemy_ids{};
    int depth_fallback_value = 0;
    int depth_fallback_tile = -1;
    int interrupted_link_tile = -1;
    int interrupted_link_front = -1;
    SectorLeaders leaders{};
    std::vector<ScsaOwnUnit> local_roster{};
    int land_own_strength = 0;
    std::uint64_t lead_enemy_unit_id = 0;
    int lead_enemy_tile = -1;
    int lead_enemy_movement = 2;
    int lead_enemy_strength = 0;
    int land_enemy_strength = 0;
    std::vector<SectorActor> visible_enemies{};
    bool has_interrupted_link = false;
    bool has_land_force = false;
    bool has_naval_force = false;
    bool national_shortage = false;
};
inline int site_importance(const CombatTileSnapshot &tile) {
    int value = 0;
    if (tile.construction) {
        value += 12 + 8 * tile.construction->level;
        if (tile.construction->capital_id >= 0) value += 45;
        if (tile.construction->type == 0)
            value += 16;
        else if (tile.construction->type == 3)
            value += 12;
    }
    if (tile.objective == 1) value += 60;
    return value;
}

// Fog-safe target completion check: reads public `tile.country` (never unobserved open-sea ship markers),
// and `tile.unit` ONLY when `visible[target] > 0`.
inline bool is_target_known_non_hostile(const CombatSnapshot &board, int country,
                                        const std::vector<std::uint8_t> &visible, int target) {
    if (target < 0 || target >= board.grid.tile_count()) return true;
    const auto &cell = board.tiles[target];
    const bool public_country =
        (visible[target] || cell.terrain_id != 1 || cell.construction.has_value()) && cell.country.has_value();
    if (public_country && countries_hostile(board, country, *cell.country)) return false;
    if (visible[target] && cell.unit && cell.force_country() &&
        countries_hostile(board, country, *cell.force_country())) {
        return false;
    }
    return visible[target] || public_country;
}
class ReachabilityCache;
struct AbstractTheaterWorld;

bool renewable_reserve(const CombatSnapshot& board, const CombatDefinitions& defs,
                       const std::map<std::uint64_t, ReserveUnit>& by_id, ReachabilityCache& routes,
                       std::uint64_t id, int target);

void search_theater_actions(const CombatSnapshot &board, const CombatDefinitions &defs, int round, int country,
                            const std::vector<std::uint8_t> &visible, const TheaterBeliefState &belief,
                            const std::vector<SectorData> &sectors, const std::vector<ReserveUnit> &reserves,
                            const std::map<std::uint64_t, ReserveUnit> &by_id, ReachabilityCache &routes,
                            const JointSearchConfig &config, size_t canonical_count, JointDecisionTrace &trace,
                            const AbstractTheaterWorld& initial);

} // namespace ew4::rules::theater_search
