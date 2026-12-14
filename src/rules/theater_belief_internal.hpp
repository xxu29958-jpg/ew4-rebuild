#pragma once
#include "rules/theater_belief.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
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

inline constexpr std::array<std::int16_t, 101> kBinaryEntropyMilli{
    0,    81,   141,  194,  242,  286,  327,  366,  402,  436,
    469,  500,  529,  557,  584,  610,  634,  658,  680,  701,
    722,  741,  760,  778,  795,  811,  827,  841,  855,  869,
    881,  893,  904,  915,  925,  934,  943,  951,  958,  965,
    971,  977,  981,  986,  990,  993,  995,  997,  999,  1000,
    1000, 1000, 999,  997,  995,  993,  990,  986,  981,  977,
    971,  965,  958,  951,  943,  934,  925,  915,  904,  893,
    881,  869,  855,  841,  827,  811,  795,  778,  760,  741,
    722,  701,  680,  658,  634,  610,  584,  557,  529,  500,
    469,  436,  402,  366,  327,  286,  242,  194,  141,  81,   0
};

inline int binary_entropy_milli(int prob_permille) {
    const int idx = std::clamp((prob_permille + 5) / 10, 0, 100);
    return kBinaryEntropyMilli[static_cast<std::size_t>(idx)];
}

inline std::uint64_t splitmix64_mix(std::uint64_t& state, std::uint64_t x) {
    state ^= x + UINT64_C(0x9e3779b97f4a7c15) + (state << 6) + (state >> 2);
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

inline int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

inline int isqrt_u64(std::uint64_t n) {
    if (n == 0) return 0;
    const double r = std::sqrt(static_cast<double>(n));
    if (r >= static_cast<double>(std::numeric_limits<int>::max())) return std::numeric_limits<int>::max();
    return static_cast<int>(std::llround(r));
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
    double factor = 1.0;
    for (int i = 0; i < age; ++i) factor *= 0.92;
    return factor;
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
    const std::vector<VanishedCandidate>& vanished,
    const std::vector<double>& national_variance,
    TheaterBeliefState& out);

} // namespace ew4::rules::belief_detail
