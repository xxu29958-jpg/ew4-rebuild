#pragma once
#include "algorithms/probability.hpp"
#include "rules/theater_belief.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace ew4::rules::belief_detail {

struct ObservationHashes {
    std::uint64_t info_set;
    std::uint64_t enemy_sample_seed;
};

ObservationHashes observation_hashes(const CombatSnapshot& board, int country, int round,
                                     std::span<const std::uint8_t> visible,
                                     const std::map<std::uint64_t, TheaterContact>& contacts, bool omit_ids);

// Unit serials link observations across turns. Their numeric values and
// allocation order convey no intelligence about a formation.
using ContactObservation = std::array<int, 12>;
inline ContactObservation contact_observation(const TheaterContact& c) {
    return {c.owner, c.last_tile, c.strength, c.seen_round, c.category, c.movement, c.transported,
            c.prev_tile, c.prev_strength, c.prev_seen_round, c.min_range, c.max_range};
}

inline int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

inline int default_min_range(ArmyCategory cat) {
    (void)cat;
    return 1;
}

inline int default_max_range(ArmyCategory cat) {
    switch (cat) {
    case ArmyCategory::artillery:
    case ArmyCategory::navy:
    case ArmyCategory::fort:
        return 2;
    case ArmyCategory::infantry:
    case ArmyCategory::cavalry:
        return 1;
    }
    return 1;
}

inline int estimate_effective_strength(const CombatDefinitions& defs, int strength, ArmyCategory cat, int terrain_id) {
    if (strength <= 0) return 0;
    if (cat == ArmyCategory::navy) return static_cast<int>(static_cast<double>(strength) * 0.5);
    if (const auto it = defs.terrain_type_by_id.find(terrain_id);
        it != defs.terrain_type_by_id.end() && it->second == 1) {
        return static_cast<int>(static_cast<double>(strength) * 0.6);
    }
    return strength;
}

inline bool is_coastal_land(const CombatSnapshot& board, int tile) {
    const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
    if (!cell.active || cell.terrain_id == 1) return false;
    for (int nb : board.grid.neighbors(tile)) {
        if (nb >= 0 && board.tiles[static_cast<std::size_t>(nb)].active &&
            board.tiles[static_cast<std::size_t>(nb)].terrain_id == 1) {
            return true;
        }
    }
    return false;
}

inline double gentle_age_decay(int age) {
    return algorithms::decay(age, 0.92);
}

inline bool observed_tile(std::span<const std::uint8_t> visible, int tile) {
    return tile >= 0 && static_cast<size_t>(tile) < visible.size() && visible[tile] != 0;
}

struct SectorObsAccum {
    int active_tiles = 0;
    int visible_tiles = 0;
    bool has_own_presence = false;
    bool has_friendly_land = false;
    bool has_hostile_port = false;
    bool has_hostile_settlement = false;
    double visible_enemy_str = 0.0;
    double contact_enemy_str = 0.0;
    double fwd_str = 0.0;
    double entrench_str = 0.0;
    double amphib_str = 0.0;
    double resight_total = 0.0;
    double retreat_str = 0.0;
    double growth_delta = 0.0;
    double growth_denom = 0.0;
};

struct VanishedCandidate {
    std::uint64_t id = 0;
    TheaterContact contact{};
    int age = 1;
    int priority = 0;
    // Valid only for one call with a fixed observer, map, clock and budget.
    std::vector<std::pair<int, int>> reach{};
};

void run_belief_propagation_and_recon(
    const CombatSnapshot& board, const CombatDefinitions& defs,
    int country, const CombatCountrySnapshot& nation, std::span<const std::uint8_t> visible,
    int tile_count, int sector_count, bool use_dbn, int max_cid, bool theater_dip,
    const std::vector<std::uint8_t>& hostile_lut,
    const std::vector<int>& own_units_or_cities,
    const std::vector<std::vector<int>>& own_anchors_by_sector,
    const std::vector<SectorObsAccum>& obs,
    const std::vector<int>& unobserved_site_tiles,
    std::vector<VanishedCandidate>& vanished,
    const std::vector<double>& national_variance, bool refit,
    TheaterBeliefState& out);

} // namespace ew4::rules::belief_detail
