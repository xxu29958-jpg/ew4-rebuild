#include "rules/ai_oep_tactics.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/damage_formula.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ew4::rules {
namespace {

inline constexpr int kMaxClusterFriendly = 8;
inline constexpr int kMaxClusterSpentFriendly = 4;
inline constexpr int kMaxClusterEnemy = 12;
inline constexpr int kMaxClusterStaticAllies = 16;
inline constexpr int kMaxClusterTiles = 96;
inline constexpr int kMaxUnitActions = 12;
inline constexpr int kMaxBlitzOptions = 4;
inline constexpr int kMaxEpistemicThreats = 12;
inline constexpr int kHashTableSize = 256; // Power of 2 > 2 * kMaxClusterTiles

// Exact weapon-vs-category multiplier table from combat_inputs.cpp.
inline constexpr std::array<std::array<float, 5>, 6> kWeaponFactors{{
    {1.0f, 1.0f, 1.0f, 0.9f, 0.8f},
    {1.0f, 1.0f, 1.0f, 1.25f, 1.2f},
    {1.3f, 1.45f, 1.0f, 0.9f, 0.8f},
    {0.95f, 0.85f, 0.95f, 1.25f, 1.2f},
    {1.1f, 1.2f, 1.0f, 1.5f, 1.5f},
    {1.0f, 1.0f, 1.0f, 0.9f, 0.8f}
}};

// Local fog-safe SplitMix64 PRNG — never touches BattleRandom / PlatformRandom / StrategyRandom.
struct SplitMix64 {
    std::uint64_t state = UINT64_C(0x243f6a8885a308d3);

    void mix(std::uint64_t x) noexcept {
        state ^= x + UINT64_C(0x9e3779b97f4a7c15) + (state << 6) + (state >> 2);
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
        z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
        state = z ^ (z >> 31);
    }

    std::uint64_t next() noexcept {
        state += UINT64_C(0x9e3779b97f4a7c15);
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
        z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
        return z ^ (z >> 31);
    }

    int next_int(int bound) noexcept {
        if (bound <= 1) return 0;
        return static_cast<int>(next() % static_cast<std::uint64_t>(bound));
    }

    bool chance(int percent) noexcept {
        return next_int(100) < percent;
    }
};

bool tile_in_bounds(const HexGrid& grid, AiSearchBounds bounds, int tile) noexcept {
    if (tile < 0 || tile >= grid.tile_count()) return false;
    const int x = tile % grid.width;
    const int y = tile / grid.width;
    return x >= bounds.left && x < bounds.right && y >= bounds.top && y < bounds.bottom;
}

bool has_adjacent_sea(const CombatSnapshot& board, int tile) noexcept {
    for (int nb : board.grid.neighbors(tile)) {
        if (nb >= 0 && board.tiles[static_cast<std::size_t>(nb)].active &&
            board.tiles[static_cast<std::size_t>(nb)].terrain_id == 1) {
            return true;
        }
    }
    return false;
}

int site_strategic_value(const CombatTileSnapshot& tile) noexcept {
    int val = 0;
    if (tile.objective == 1) {
        val = 240;
    } else if (tile.construction && tile.construction->capital_id >= 0) {
        val = 200;
    } else if (tile.construction) {
        const auto& b = *tile.construction;
        switch (b.type) {
        case 0: val = 105 + 18 * b.level; break;
        case 1:
        case 2: val = 95 + 15 * b.level; break;
        case 3: val = 110 + 16 * b.level; break;
        case 4: val = 28 + 6 * b.level; break;
        default: val = 45; break;
        }
    }
    return val;
}

int estimate_move_hex_radius(const CombatSnapshot& board, const CombatDefinitions& defs,
                             int tile, const CombatUnitSnapshot& unit) noexcept {
    if (unit.movement <= 0 || unit.morale == -3) return 0;
    const auto& army = defs.armies.at(unit.definition_index);
    const bool on_sea = board.tiles[static_cast<std::size_t>(tile)].terrain_id == 1;
    if (unit.transported && on_sea) return 2;
    if (army.category == ArmyCategory::navy) return std::clamp(unit.movement, 1, 8);
    const auto it = defs.terrain_movement.find(0);
    const int base_cost = (it != defs.terrain_movement.end() && it->second > 0) ? it->second : 2;
    return std::clamp((unit.movement + base_cost - 1) / base_cost, 1, 6);
}

int equipment_bonus_safe(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                         int function, std::optional<ArmyCategory> target) {
    if (!unit.commander) return 0;
    int sum = 0;
    for (const auto id : unit.commander->items) {
        if (id < 0) continue;
        const auto it = definitions.items.find(id);
        if (it == definitions.items.end() || it->second.function != function) continue;
        if (target && it->second.target_category != -1 &&
            it->second.target_category != static_cast<int>(*target)) {
            continue;
        }
        sum += it->second.value;
    }
    return sum;
}

bool unit_ignores_terrain(const CombatDefinitions& defs, const CombatUnitSnapshot& unit,
                          ArmyCategory category) {
    if (category == ArmyCategory::infantry) return commander_has_skill(defs, unit, 14);
    if (category == ArmyCategory::cavalry) return commander_has_skill(defs, unit, 9);
    if (category == ArmyCategory::artillery) return commander_has_skill(defs, unit, 5);
    return false;
}

int unit_max_movement_value(const CombatDefinitions& defs, const CombatUnitSnapshot& unit) {
    const int base = defs.armies.at(unit.definition_index).movement;
    if (base <= 0) return 0;
    return base + commander_movement_bonus(unit, defs);
}

struct ScannedEnemySummary {
    int tile = -1;
    ArmyCategory category = ArmyCategory::infantry;
    int strength = 0;
    int max_strength = 100;
    int min_range = 1;
    int max_range = 1;
    int move_radius = 2;
    bool on_site = false;
    bool coastal_site = false;
    bool is_objective = false;
    bool has_commander = false;
};

struct ScannedHostileSite {
    int tile = -1;
    int value = 0;
    bool is_coastal = false;
    bool visible_occupied = false;
};

struct ScannedOwnSite {
    int tile = -1;
    int value = 0;
    bool threatened = false;
};

struct ScannedEpistemicThreat {
    int tile = -1;
    int min_range = 1;
    int max_range = 1;
    int prob_permille = 0;
    int strength = 0;
};

struct BoardTacticalScan {
    std::vector<ScannedEnemySummary> visible_enemies;
    std::vector<ScannedHostileSite> hostile_sites;
    std::vector<ScannedOwnSite> own_sites;
    std::vector<ScannedEpistemicThreat> epistemic_threats;
};

BoardTacticalScan scan_board_tactically(const CombatSnapshot& position,
                                        const CombatDefinitions& definitions,
                                        int country,
                                        AiSearchBounds bounds,
                                        std::span<const std::uint8_t> vis,
                                        const TheaterBeliefState* belief) {
    BoardTacticalScan scan;
    const int w = position.grid.width;
    scan.visible_enemies.reserve(32);
    scan.hostile_sites.reserve(32);
    scan.own_sites.reserve(24);
    scan.epistemic_threats.reserve(16);

    auto inspect_visible_enemy = [&](int tid, const CombatTileSnapshot& tile, bool is_site) {
        if (!tile.unit || !tile_hostile_to(position, country, tile)) return;
        const auto& u = *tile.unit;
        const auto& army = definitions.armies.at(u.definition_index);
        const int mrad = std::max(1, estimate_move_hex_radius(position, definitions, tid, u));
        const bool coastal_site =
            is_site && (tile.terrain_id == 1 || has_adjacent_sea(position, tid));
        scan.visible_enemies.push_back({
            tid,
            army.category,
            u.strength,
            std::max(1, u.maximum_strength),
            army.minimum_range,
            army.maximum_range,
            mrad,
            is_site,
            coastal_site,
            u.objective == 1 || tile.objective == 1,
            u.commander.has_value()
        });
    };

    const std::int64_t area = static_cast<std::int64_t>(std::max(0, bounds.right - bounds.left)) *
                              static_cast<std::int64_t>(std::max(0, bounds.bottom - bounds.top));
    if (vis.empty() || area <= 4096) {
        for (int y = bounds.top; y < bounds.bottom; ++y) {
            for (int x = bounds.left; x < bounds.right; ++x) {
                const int tid = y * w + x;
                const auto& tile = position.tiles[static_cast<std::size_t>(tid)];
                if (!tile.active) continue;
                const bool directly_vis = is_tile_directly_visible(position, vis, tid);
                const bool known_owner = directly_vis || tile.terrain_id != 1 || tile.construction.has_value();
                if (!directly_vis && !tile.construction && tile.objective == 0) {
                    continue;
                }
                if (directly_vis && !tile.unit && !tile.construction && tile.objective == 0) {
                    continue;
                }
                const int sval = site_strategic_value(tile);
                const bool is_site = (sval >= 60);
                if (directly_vis) {
                    inspect_visible_enemy(tid, tile, is_site);
                }
                // Strictly fog-safe: never read open-sea `tile.country` without a port/construction when unobserved!
                if (is_site && known_owner && tile.country) {
                    if (countries_hostile(position, country, *tile.country)) {
                        const bool vis_occ = directly_vis && tile.unit.has_value();
                        const bool coastal_site =
                            tile.terrain_id == 1 || has_adjacent_sea(position, tid);
                        scan.hostile_sites.push_back({tid, sval, coastal_site, vis_occ});
                    } else if (*tile.country == country) {
                        scan.own_sites.push_back({tid, sval, false});
                    }
                }
            }
        }
    } else {
        // Large-map fast path: scan the compact L1-resident visibility mask for visible enemies,
        // and scan country territory_order indices for public strategic sites (avoids scanning
        // 11.9 MB of unseen empty tiles per unit tick while staying 100% fog-safe & deterministic).
        for (int y = bounds.top; y < bounds.bottom; ++y) {
            const int row_base = y * w;
            for (int x = bounds.left; x < bounds.right; ++x) {
                const int tid = row_base + x;
                if (static_cast<std::size_t>(tid) >= vis.size() || vis[static_cast<std::size_t>(tid)] == 0) {
                    continue;
                }
                const auto& tile = position.tiles[static_cast<std::size_t>(tid)];
                if (!tile.active || !tile.unit) continue;
                const int sval = site_strategic_value(tile);
                inspect_visible_enemy(tid, tile, sval >= 60);
            }
        }
        for (const auto& [cid, nation_state] : position.countries) {
            const bool is_own = (cid == country);
            const bool is_foe = !is_own && countries_hostile(position, country, cid);
            if (!is_own && !is_foe) continue;
            for (const int tid : nation_state.territory_order) {
                if (!tile_in_bounds(position.grid, bounds, tid)) continue;
                const auto& tile = position.tiles[static_cast<std::size_t>(tid)];
                if (!tile.active) continue;
                if (!tile.construction && tile.objective == 0) continue;
                const bool directly_vis = is_tile_directly_visible(position, vis, tid);
                // Strictly fog-safe: open-sea tiles without a port enter territory_order strictly via ship occupation.
                if (!directly_vis && tile.terrain_id == 1 && !tile.construction) continue;
                const int sval = site_strategic_value(tile);
                if (sval < 60) continue;
                if (is_foe) {
                    const bool vis_occ = directly_vis && tile.unit.has_value();
                    const bool coastal_site =
                        tile.terrain_id == 1 || has_adjacent_sea(position, tid);
                    scan.hostile_sites.push_back({tid, sval, coastal_site, vis_occ});
                } else {
                    scan.own_sites.push_back({tid, sval, false});
                }
            }
        }
        std::sort(scan.hostile_sites.begin(), scan.hostile_sites.end(),
                  [](const ScannedHostileSite& a, const ScannedHostileSite& b) { return a.tile < b.tile; });
        std::sort(scan.own_sites.begin(), scan.own_sites.end(),
                  [](const ScannedOwnSite& a, const ScannedOwnSite& b) { return a.tile < b.tile; });
    }

    // Collect epistemic threats strictly from `belief->tile_beliefs` (O(|beliefs|), deterministic sort).
    if (position.city_industry && belief != nullptr) {
        for (const auto& [tid, tb] : belief->tile_beliefs) {
            if (tb.presence_prob_permille < 350 || tb.expected_strength <= 0) continue;
            if (!tile_in_bounds(position.grid, bounds, tid)) continue;
            if (!position.tiles[static_cast<std::size_t>(tid)].active) continue;
            if (is_tile_directly_visible(position, vis, tid)) continue;
            const auto ev = query_epistemic_tile(position, definitions, country, vis, belief, tid);
            if (ev.has_hostile_unit && ev.presence_prob_permille >= 350) {
                scan.epistemic_threats.push_back({
                    tid, ev.min_range, ev.max_range, ev.presence_prob_permille, ev.strength
                });
            }
        }
        std::sort(scan.epistemic_threats.begin(), scan.epistemic_threats.end(),
                  [](const ScannedEpistemicThreat& a, const ScannedEpistemicThreat& b) {
                      return a.tile < b.tile;
                  });
    }

    // Mark own sites threatened by visible enemies (within distance 3) or high-confidence belief (distance 2).
    for (auto& own : scan.own_sites) {
        for (const auto& foe : scan.visible_enemies) {
            if (static_cast<std::int64_t>(position.grid.distance(own.tile, foe.tile)) <=
                std::max<std::int64_t>(3, static_cast<std::int64_t>(foe.move_radius) + foe.max_range)) {
                own.threatened = true;
                break;
            }
        }
        if (!own.threatened) {
            for (const auto& ep : scan.epistemic_threats) {
                if (ep.prob_permille >= 450 && position.grid.distance(own.tile, ep.tile) <= 2) {
                    own.threatened = true;
                    break;
                }
            }
        }
    }
    return scan;
}

// -----------------------------------------------------------------------------
// Stack-Allocated L1-Resident LocalClusterState Forward Simulator
// (ZERO heap allocations inside the inner evolutionary loop!)
// -----------------------------------------------------------------------------

enum class OepActionKind : std::uint8_t {
    wait = 0,
    attack_only = 1,
    move_only = 2,
    move_attack = 3
};

struct OepAction {
    OepActionKind kind = OepActionKind::wait;
    std::int8_t landing_idx = -1;
    std::int8_t target_idx = -1;
    std::int8_t target_enemy_slot = -1;
    std::int8_t via_tile_idx = -1;
    bool requires_vacant_landing = false;
    bool is_retreat = false;
    bool is_objective_capture = false;
    bool is_amphibious_stage = false;
    bool creates_pincer = false;
    bool is_standoff_screen = false;
    std::int16_t prior_score = 0;
};

struct BlitzOption {
    OepActionKind kind = OepActionKind::wait; // wait = none, move_only = occupy, attack_only = 2nd attack
    std::int8_t dest_idx = -1;                // landing_idx (move_only) or target_idx (attack_only)
    std::int8_t target_enemy_slot = -1;
};

struct SimTile {
    std::int32_t world_tile = -1;
    std::int8_t occupant_side = 0;   // 0 empty, 1 friendly cluster, 2 enemy cluster, 3 static ally
    std::int8_t occupant_slot = -1;
    std::int8_t owner_side = 0;      // 0 none/neutral, 1 friendly, 2 hostile, 3 allied non-self
    std::int8_t terrain_id = 0;
    std::int8_t vegetation = 0;
    std::int8_t terrain_type = 0;
    std::int8_t construction_type = -1;
    std::int8_t construction_level = 0;
    std::int8_t construction_durability = 100;
    std::int8_t installation = -1;
    std::int8_t installation_durability = 100;
    std::int8_t objective = 0;
    std::int8_t fire = 0;
    bool is_capital = false;
    bool is_coastal = false;
    bool initially_threatened_own_site = false;
    std::int16_t supply_value = 0;
    std::int16_t city_value = 0;
    std::int16_t choke_val = 0;
    std::int8_t move_cost = 2;
    std::uint8_t river_edges = 0;
    std::uint8_t bridge_edges = 0;
    std::uint8_t sea_blocked_edges = 0;
    std::uint8_t active_nbr_mask = 0;
    std::uint8_t ext_friendly_unit_mask = 0;
    std::uint8_t ext_hostile_unit_mask = 0;
    std::uint8_t ext_friendly_trench_mask = 0;
    std::uint8_t ext_hostile_trench_mask = 0;
    std::int16_t ext_friendly_aura_atk = 0;
    std::int16_t ext_friendly_aura_def = 0;
    std::int16_t ext_hostile_aura_atk = 0;
    std::int16_t ext_hostile_aura_def = 0;
    std::array<std::int8_t, 6> nbr{-1, -1, -1, -1, -1, -1};
};

struct SimUnit {
    std::int8_t tile_idx = -1;
    std::int8_t start_tile_idx = -1;
    std::int16_t strength = 0;
    std::int16_t max_strength = 100;
    std::int16_t movement = 0;
    std::int16_t max_movement = 0;
    std::int8_t morale = 0;
    std::int8_t base_morale = 0;
    std::int8_t morale_duration = 0;
    std::int8_t morale_situation = 0;
    std::int8_t morale_pressure = 0;
    std::int8_t fort_cooldown = 0;
    std::int8_t veteran_level = 0;
    std::int8_t grade = 0;
    std::int8_t army_type = 0;
    ArmyCategory category = ArmyCategory::infantry;
    std::int8_t weapon = 0;
    std::int8_t min_range = 1;
    std::int8_t max_range = 1;
    std::int16_t min_attack = 10;
    std::int16_t max_attack = 10;
    std::int16_t cmd_cat_ability = 0;
    std::int16_t equip_attack = 0;
    std::int16_t equip_defense = 0;
    std::int16_t aura_attack = 0;
    std::int16_t aura_defense = 0;
    OrdnanceId equipment = OrdnanceId::none;
    bool alive = true;
    bool attack_blocked = false;
    bool transported = false;
    bool has_commander = false;
    bool is_objective = false;
    bool use_full_strength_rolls = false;
    bool has_steady_skill = false;
    bool has_skill_3 = false;
    bool has_skill_4 = false;
    bool has_skill_16 = false;
    bool has_skill_17_or_item12 = false;
    bool has_skill_22 = false;
    bool has_skill_29 = false;
    bool has_skill_31 = false;
    bool has_skill_32 = false;
    bool ignores_terrain = false;
    bool geography = false;
    bool is_garrison_reserved = false;
    bool is_ai_defense_bonus_active = false;
    float country_defense_bonus = 0.0f;
    std::int8_t turns_isolated = 0;
    std::int8_t behavior = 0;
};

struct StaticAllyAura {
    std::int8_t tile_idx = -1;
    ArmyCategory category = ArmyCategory::infantry;
    std::int16_t aura_attack = 0;
    std::int16_t aura_defense = 0;
};

struct LocalClusterState {
    int tile_count = 0;
    int friendly_count = 0;
    int spent_friendly_count = 0;
    int enemy_count = 0;
    int static_ally_count = 0;
    std::array<SimTile, kMaxClusterTiles> tiles{};
    std::array<SimUnit, kMaxClusterFriendly> friendlies{};
    std::array<SimUnit, kMaxClusterSpentFriendly> spent_friendlies{};
    std::array<SimUnit, kMaxClusterEnemy> enemies{};
    std::array<StaticAllyAura, kMaxClusterStaticAllies> static_allies{};
};

struct WorldToLocalMap {
    std::array<std::int32_t, kHashTableSize> keys{};
    std::array<std::int8_t, kHashTableSize> vals{};

    WorldToLocalMap() {
        keys.fill(-1);
        vals.fill(-1);
    }

    void insert(int world_tile, std::int8_t local_idx) noexcept {
        std::uint32_t h = (static_cast<std::uint32_t>(world_tile) * UINT32_C(2654435761)) & (kHashTableSize - 1);
        for (int step = 0; step < kHashTableSize; ++step) {
            const std::size_t slot = static_cast<std::size_t>((h + static_cast<std::uint32_t>(step)) & (kHashTableSize - 1));
            if (keys[slot] == -1 || keys[slot] == world_tile) {
                keys[slot] = world_tile;
                vals[slot] = local_idx;
                return;
            }
        }
    }

    std::int8_t find(int world_tile) const noexcept {
        if (world_tile < 0) return -1;
        std::uint32_t h = (static_cast<std::uint32_t>(world_tile) * UINT32_C(2654435761)) & (kHashTableSize - 1);
        for (int step = 0; step < kHashTableSize; ++step) {
            const std::size_t slot = static_cast<std::size_t>((h + static_cast<std::uint32_t>(step)) & (kHashTableSize - 1));
            if (keys[slot] == -1) return -1;
            if (keys[slot] == world_tile) return vals[slot];
        }
        return -1;
    }
};

struct ClusterContext {
    const CombatSnapshot* board = nullptr;
    const CombatDefinitions* defs = nullptr;
    HexGrid grid{};
    int country = -1;
    int directive_target = -1;
    FrontMission directive_mission = FrontMission::advance;
    int objective_idx = -1;
    int rally_tile = -1;
    std::array<int, kMaxClusterTiles> order_distance{};
    float mission_weight = 0.0f;
    bool has_assault_corps = false;
    bool dynamic_battlefield = false;
    bool city_industry = false;
    int inf_move_cost = 2;
    DoctrineWeightProfile doctrine{};
    float w_off = 1.0f;
    float w_def = 1.0f;
    float w_siege = 1.0f;
    float w_flank = 1.0f;
    float w_amph = 1.0f;

    WorldToLocalMap tile_map{};
    LocalClusterState initial_state{};

    std::array<int, kMaxClusterFriendly> friendly_world_tiles{};
    std::array<int, kMaxClusterFriendly> friendly_territory_rank{};
    std::array<UnitAbstractionTier, kMaxClusterFriendly> friendly_tiers{};
    std::array<bool, kMaxClusterFriendly> friendly_can_move{};
    std::array<bool, kMaxClusterFriendly> friendly_can_attack{};
    std::array<bool, kMaxClusterFriendly> friendly_can_wait{};
    std::array<bool, kMaxClusterFriendly> friendly_amphibious{};

    std::array<std::array<OepAction, kMaxUnitActions>, kMaxClusterFriendly> actions{};
    std::array<int, kMaxClusterFriendly> action_counts{};
    std::array<std::array<BlitzOption, kMaxBlitzOptions>, kMaxClusterFriendly> blitz_options{};
    std::array<int, kMaxClusterFriendly> blitz_counts{};

    // Precomputed terrain/installation/construction defense penalties (fast flat lookup).
    std::array<DefensePenalties, 16> terrain_pen_table{};
    std::array<DefensePenalties, 8> inst_pen_table{};
    std::array<std::array<std::int16_t, 8>, 8> construction_avoid_table{};

    // Epistemic danger tiles (strictly from !visible tiles via query_epistemic_tile).
    std::array<ScannedEpistemicThreat, kMaxEpistemicThreats> epistemic_threats{};
    int epistemic_threat_count = 0;

    // Track actual vacant reachable world tiles per friendly unit for strict AiPlan legality verification.
    std::array<std::vector<int>, kMaxClusterFriendly> legal_vacant_world_landings{};
};

// The same board-state value is differenced across all three plies. A counter-turn
// recapture therefore removes the credit for opening the corridor or taking the city.
double objective_value(const ClusterContext& ctx, const LocalClusterState& state) noexcept {
    if (ctx.objective_idx < 0 || ctx.mission_weight == 0.0f) return 0;
    const auto& tile = state.tiles[static_cast<std::size_t>(ctx.objective_idx)];
    const auto& initial = ctx.initial_state.tiles[static_cast<std::size_t>(ctx.objective_idx)];
    const bool held = tile.owner_side == 1 || tile.owner_side == 3;
    const bool covered = tile.occupant_side == 1 || tile.occupant_side == 3;
    const bool enemy = tile.occupant_side == 2;
    // A sortie (or a fleet sailing off its reported hex) does not destroy the unit.
    const int garrison = initial.occupant_side == 2 ?
        state.enemies[static_cast<std::size_t>(initial.occupant_slot)].strength : 0;
    double value = 0;
    switch (ctx.directive_mission) {
    case FrontMission::advance:
        value = -0.85 * garrison;
        if (tile.terrain_id == 1 && tile.construction_type < 0) break;
        value += (held ? 115 : 0) - (enemy ? 42 : 0);
        if (!held && tile.construction_type >= 0) value -= 0.55 * tile.construction_durability * ctx.w_siege;
        if (!held && tile.installation >= 0) value -= 0.35 * tile.installation_durability * ctx.w_siege;
        break;
    case FrontMission::restore_supply:
        value = (held ? 150 : 0) - (enemy ? 105 : 0) - garrison;
        break;
    case FrontMission::defend:
        value = (held ? 120 : 0) + (covered ? 60 : 0) - (enemy ? 55 : 0);
        break;
    case FrontMission::regroup:
        break;
    }
    return ctx.mission_weight * value;
}

bool preserving_force(const ClusterContext& ctx) noexcept {
    return ctx.mission_weight > 0 && (ctx.directive_mission == FrontMission::defend ||
                                      ctx.directive_mission == FrontMission::regroup);
}

bool vulnerable_corps(const SimUnit& unit) noexcept {
    return unit.has_commander || unit.category == ArmyCategory::artillery ||
           unit.strength * 2 <= unit.max_strength || (unit.veteran_level > 0 && unit.strength * 3 <= unit.max_strength * 2);
}

int mission_progress(const ClusterContext& ctx, const SimUnit& unit, int source_idx, int landing_idx) noexcept {
    const int from = ctx.order_distance[static_cast<std::size_t>(source_idx)];
    const int to = ctx.order_distance[static_cast<std::size_t>(landing_idx)];
    if (from < 0 || from > 16 || from == to) return 0;
    const bool regroup = ctx.directive_mission == FrontMission::regroup;
    const int stand_off = regroup ? 0 : std::max(0, static_cast<int>(unit.max_range) - 1);
    const int gain = std::max(0, from - stand_off) - std::max(0, to - stand_off);
    const int weight = regroup && vulnerable_corps(unit) ? 27 : 15;
    return static_cast<int>(gain * weight * static_cast<double>(ctx.mission_weight));
}

int sim_damage_roll_count(const SimUnit& u) noexcept {
    constexpr std::array<int, 6> thresholds{5, 15, 30, 50, 65, 80};
    const int pct = u.use_full_strength_rolls
        ? 100
        : (static_cast<int>(u.strength) * 100) / std::max(1, static_cast<int>(u.max_strength));
    for (int idx = static_cast<int>(u.grade) + 3; idx >= 0; --idx) {
        if (pct > thresholds[static_cast<std::size_t>(idx)]) return idx + 2;
    }
    return 1;
}

int sim_effective_morale(const SimUnit& u) noexcept {
    int val = u.base_morale;
    if (u.morale_duration <= 2) {
        int pen = 0;
        if (u.morale_situation == 1) pen = -1;
        else if (u.morale_situation == 2) pen = -2;
        if (u.morale_pressure > 1 && !u.has_skill_22) {
            pen = std::max(-3, pen - static_cast<int>(u.morale_pressure) + 1);
        }
        val = std::max(-3, val + pen);
    }
    if (val < 0 && u.has_skill_3) val = 0;
    return val;
}

bool sim_is_trench_or_bunker(std::int8_t inst) noexcept {
    return inst == 0 || inst == 2;
}

bool sim_is_connected_trench(const ClusterContext& ctx, const LocalClusterState& st, int idx) noexcept {
    if (!ctx.dynamic_battlefield || idx < 0 || idx >= st.tile_count) return false;
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    if (tile.terrain_id == 1 || !sim_is_trench_or_bunker(tile.installation) ||
        tile.installation_durability < 30 || tile.owner_side == 0) {
        return false;
    }
    const bool friendly_trench = (tile.owner_side == 1 || tile.owner_side == 3);
    int connected = 0;
    for (int d = 0; d < 6; ++d) {
        const int nb = tile.nbr[static_cast<std::size_t>(d)];
        if (nb >= 0) {
            const auto& nt = st.tiles[static_cast<std::size_t>(nb)];
            if (nt.terrain_id != 1 && sim_is_trench_or_bunker(nt.installation) &&
                nt.installation_durability >= 30 && nt.owner_side != 0) {
                const bool nb_friendly = (nt.owner_side == 1 || nt.owner_side == 3);
                if (nb_friendly == friendly_trench) ++connected;
            }
        } else {
            const std::uint8_t mask = friendly_trench ? tile.ext_friendly_trench_mask : tile.ext_hostile_trench_mask;
            if ((mask & static_cast<std::uint8_t>(1u << d)) != 0) ++connected;
        }
    }
    return connected >= 2;
}

bool sim_dir_has_enemy_unit(const LocalClusterState& st, int idx, int dir, std::int8_t side) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    const int nb = tile.nbr[static_cast<std::size_t>(dir)];
    const bool is_friendly = (side == 1 || side == 3);
    if (nb >= 0) {
        const std::int8_t occ = st.tiles[static_cast<std::size_t>(nb)].occupant_side;
        if (occ == 0) return false;
        return is_friendly ? (occ == 2) : (occ == 1 || occ == 3);
    }
    const std::uint8_t mask = is_friendly ? tile.ext_hostile_unit_mask : tile.ext_friendly_unit_mask;
    return (mask & static_cast<std::uint8_t>(1u << dir)) != 0;
}

bool sim_has_opposed_enemies(const LocalClusterState& st, int idx, std::int8_t side) noexcept {
    for (int d = 0; d < 3; ++d) {
        if (sim_dir_has_enemy_unit(st, idx, d, side) &&
            sim_dir_has_enemy_unit(st, idx, d + 3, side)) {
            return true;
        }
    }
    return false;
}

bool sim_is_surrounded(const LocalClusterState& st, int idx, std::int8_t side) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    if (tile.active_nbr_mask == 0) return false;
    for (int d = 0; d < 6; ++d) {
        if ((tile.active_nbr_mask & static_cast<std::uint8_t>(1u << d)) == 0) continue;
        if (!sim_dir_has_enemy_unit(st, idx, d, side)) return false;
    }
    return true;
}

void sim_update_unit_morale_at(const ClusterContext& ctx, LocalClusterState& st, int idx) noexcept {
    if (idx < 0 || idx >= st.tile_count) return;
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    if (tile.occupant_side != 1 && tile.occupant_side != 2) return;
    SimUnit& u = (tile.occupant_side == 1)
        ? st.friendlies[static_cast<std::size_t>(tile.occupant_slot)]
        : st.enemies[static_cast<std::size_t>(tile.occupant_slot)];
    if (!u.alive) return;

    std::int8_t sit = 0;
    if (sim_is_surrounded(st, idx, tile.occupant_side)) {
        sit = 2;
    } else if (sim_has_opposed_enemies(st, idx, tile.occupant_side) &&
               !sim_is_connected_trench(ctx, st, idx)) {
        sit = 1;
    }
    if (u.morale_situation != sit) {
        u.morale_situation = sit;
        u.morale = static_cast<std::int8_t>(sim_effective_morale(u));
    }
}

void sim_update_neighbor_morale(const ClusterContext& ctx, LocalClusterState& st, int center_idx) noexcept {
    if (center_idx < 0 || center_idx >= st.tile_count) return;
    sim_update_unit_morale_at(ctx, st, center_idx);
    const auto nbrs = st.tiles[static_cast<std::size_t>(center_idx)].nbr;
    for (int nb : nbrs) {
        if (nb >= 0) sim_update_unit_morale_at(ctx, st, nb);
    }
}

void sim_adjacent_auras(const LocalClusterState& st, int idx, std::int8_t side,
                        int& out_atk, int& out_def) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    const bool is_friendly = (side == 1 || side == 3);
    out_atk = is_friendly ? tile.ext_friendly_aura_atk : tile.ext_hostile_aura_atk;
    out_def = is_friendly ? tile.ext_friendly_aura_def : tile.ext_hostile_aura_def;
    for (int nb : tile.nbr) {
        if (nb < 0) continue;
        const auto& nt = st.tiles[static_cast<std::size_t>(nb)];
        if (nt.occupant_side == 0) continue;
        const bool nb_friendly = (nt.occupant_side == 1 || nt.occupant_side == 3);
        if (nb_friendly != is_friendly) continue;
        if (nt.occupant_side == 1) {
            const auto& u = st.friendlies[static_cast<std::size_t>(nt.occupant_slot)];
            out_atk += u.aura_attack;
            out_def += u.aura_defense;
        } else if (nt.occupant_side == 2) {
            const auto& u = st.enemies[static_cast<std::size_t>(nt.occupant_slot)];
            out_atk += u.aura_attack;
            out_def += u.aura_defense;
        } else if (nt.occupant_side == 3) {
            const auto& a = st.static_allies[static_cast<std::size_t>(nt.occupant_slot)];
            out_atk += a.aura_attack;
            out_def += a.aura_defense;
        }
    }
}

float sim_tile_defense_reduction(const ClusterContext& ctx, const LocalClusterState& st,
                                 int target_idx, ArmyCategory source_cat,
                                 bool ignore_construction, const SimUnit& defender) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(target_idx)];
    const std::size_t group = static_cast<std::size_t>(std::min(static_cast<int>(source_cat), 2));
    float reduction = 0.0f;
    if (tile.construction_type >= 0) {
        if (!ignore_construction && tile.construction_type < 8 &&
            tile.construction_level > 0 && tile.construction_level <= 8) {
            reduction = static_cast<float>(
                ctx.construction_avoid_table[static_cast<std::size_t>(tile.construction_type)]
                                            [static_cast<std::size_t>(tile.construction_level - 1)]) / 100.0f;
            if (ctx.dynamic_battlefield) {
                const int dur = tile.construction_durability;
                if (dur < 30) reduction = 0.0f;
                else if (dur < 70) reduction *= 0.55f;
            }
        }
    } else {
        int ttype = tile.terrain_type;
        if (tile.vegetation > 1) ttype = 3;
        else if (tile.vegetation == 1) ttype = 2;
        if (ttype >= 0 && ttype < 16) {
            reduction = static_cast<float>(ctx.terrain_pen_table[static_cast<std::size_t>(ttype)][group]) / 100.0f;
        }
        if (tile.installation >= 0 && tile.installation < 8) {
            const float base = static_cast<float>(
                ctx.inst_pen_table[static_cast<std::size_t>(tile.installation)][group]) / 100.0f;
            float fort_red = base;
            if (ctx.dynamic_battlefield) {
                const int dur = tile.installation_durability;
                if (dur < 30) {
                    fort_red = 0.0f;
                } else if (sim_is_trench_or_bunker(tile.installation)) {
                    const bool ranged = source_cat == ArmyCategory::artillery || source_cat == ArmyCategory::navy;
                    const float full = std::max(base, ranged ? 0.25f : 0.12f);
                    fort_red = dur >= 70 ? full : (full * 0.5f);
                    if (sim_is_connected_trench(ctx, st, target_idx)) fort_red += 0.05f;
                } else {
                    fort_red = dur >= 70 ? base : (base * 0.55f);
                }
            }
            reduction = std::max(reduction, fort_red);
        }
    }
    if (defender.is_ai_defense_bonus_active) {
        reduction += defender.country_defense_bonus;
    }
    return std::clamp(reduction, 0.0f, 0.90f);
}

int sim_expected_one_way_damage(const ClusterContext& ctx, const LocalClusterState& st,
                                int src_idx, int dst_idx,
                                const SimUnit& src, const SimUnit& dst,
                                std::int8_t src_side, std::int8_t dst_side,
                                bool is_counterattack) noexcept {
    const auto& src_tile = st.tiles[static_cast<std::size_t>(src_idx)];
    const auto& dst_tile = st.tiles[static_cast<std::size_t>(dst_idx)];

    const int src_rolls = sim_damage_roll_count(src);
    const int dst_rolls = sim_damage_roll_count(dst);

    float expected_sum = 0.0f;
    if (src.max_attack <= src.min_attack) {
        expected_sum = static_cast<float>(src_rolls * src.min_attack);
    } else {
        const float half_max = 0.5f * static_cast<float>(src.max_attack);
        const float face_avg = src.has_skill_31
            ? (0.90f * half_max + 0.10f * static_cast<float>(src.max_attack))
            : half_max;
        expected_sum = static_cast<float>(src_rolls) * face_avg;
    }

    // Flat modifiers matching damage_formula.cpp verbatim.
    int src_morale_atk = 0;
    if (src.morale == 1) src_morale_atk = src_rolls;
    else if (src.morale == -1) src_morale_atk = -src_rolls;
    else if (src.morale < -1) src_morale_atk = -2 * src_rolls;

    int dst_morale_def = 0;
    if (dst.morale == -1) dst_morale_def = -dst_rolls;
    else if (dst.morale < -1) dst_morale_def = -2 * dst_rolls;

    int src_adj_atk = 0, src_adj_def = 0;
    int dst_adj_atk = 0, dst_adj_def = 0;
    sim_adjacent_auras(st, src_idx, src_side, src_adj_atk, src_adj_def);
    sim_adjacent_auras(st, dst_idx, dst_side, dst_adj_atk, dst_adj_def);

    const int atk_flat = src_morale_atk
        + static_cast<int>(src.cmd_cat_ability) * std::min(src_rolls, 5)
        + static_cast<int>(src.equip_attack) + src_adj_atk;
    const int def_flat = dst_morale_def
        + static_cast<int>(dst.equip_defense) + dst_adj_def
        + 2 * std::min(static_cast<int>(dst.veteran_level), 5);

    const float raw = expected_sum + static_cast<float>(atk_flat - def_flat);

    // Direction multipliers matching combat_inputs.cpp:235-286 verbatim.
    float mult = kWeaponFactors[static_cast<std::size_t>(std::clamp<int>(src.weapon, 0, 5))]
                               [static_cast<std::size_t>(std::clamp<int>(static_cast<int>(dst.category), 0, 4))];
    if (src_tile.terrain_id == 1 && src.category != ArmyCategory::navy && !src.has_skill_17_or_item12) {
        mult *= 0.8f;
    }
    if (src.equipment == OrdnanceId::gribeauval_carriage) mult *= 1.14f;
    if (src.equipment == OrdnanceId::siege_mortar &&
        (dst_tile.construction_type >= 0 || dst.category == ArmyCategory::fort)) {
        mult *= 1.45f;
    }
    if (src.equipment == OrdnanceId::rifled_carbine &&
        (src_tile.vegetation > 0 || src_tile.construction_type >= 0)) {
        mult *= 1.18f;
    }
    if (src.equipment == OrdnanceId::heavy_cuirass) mult *= 1.12f;
    if (dst.equipment == OrdnanceId::heavy_cuirass) mult *= 0.82f;
    if (dst.category == ArmyCategory::navy && dst.has_skill_16) mult *= 0.9f;
    if (dst.category == ArmyCategory::fort && src.has_skill_4) mult *= 1.5f;
    if (src.army_type == 12) {
        if (dst.category == ArmyCategory::fort) {
            mult *= 1.8f;
        } else if (dst_tile.construction_type >= 0) {
            const auto& checked = is_counterattack ? src_tile : dst_tile;
            if (checked.construction_type != 4) mult *= 1.4f;
        }
    }
    if (src.army_type == 21) {
        if (dst.category == ArmyCategory::navy) mult += mult;
        else if (dst_tile.terrain_id != 1) mult *= 0.5f;
    }
    if (ctx.dynamic_battlefield &&
        (src.category == ArmyCategory::infantry || src.category == ArmyCategory::cavalry) &&
        sim_is_trench_or_bunker(dst_tile.installation) && dst_tile.installation_durability >= 30) {
        const bool src_same_trench = sim_is_trench_or_bunker(src_tile.installation) &&
            src_tile.owner_side != 0 && dst_tile.owner_side != 0 &&
            ((src_tile.owner_side == 1 || src_tile.owner_side == 3) ==
             (dst_tile.owner_side == 1 || dst_tile.owner_side == 3));
        if (!src_same_trench) {
            mult *= (dst_tile.installation_durability >= 70) ? 0.90f : 0.95f;
        }
    }

    float def_red = 0.0f;
    if (!src.ignores_terrain) {
        def_red = sim_tile_defense_reduction(ctx, st, dst_idx, src.category, src.has_skill_29, dst);
    }

    const float scaled_f = (1.0f - def_red) * mult * raw;
    int dmg = std::max(1, static_cast<int>(scaled_f));
    if (dst.has_skill_32) {
        dmg = std::max(1, static_cast<int>(std::lround(0.90 * static_cast<double>(dmg) + 0.10)));
    }
    return dmg;
}

bool sim_counterattack_eligible(const ClusterContext& ctx, const LocalClusterState& st,
                                int src_idx, int dst_idx,
                                const SimUnit& src, const SimUnit& dst) noexcept {
    if (src.army_type == 13 || dst.army_type == 13) return false;
    if (dst.morale == -3) return false;
    if (dst.category == ArmyCategory::fort && dst.fort_cooldown > 0) return false;
    const int d = ctx.grid.distance(st.tiles[static_cast<std::size_t>(src_idx)].world_tile,
                                    st.tiles[static_cast<std::size_t>(dst_idx)].world_tile);
    return d >= dst.min_range && d <= dst.max_range;
}

void sim_apply_structure_wear(const ClusterContext& ctx, SimTile& dst_tile,
                              const SimUnit& attacker, int dealt) noexcept {
    if (!ctx.dynamic_battlefield || dealt <= 0) return;
    if (dst_tile.construction_type >= 0) {
        int loss = 0;
        if (attacker.category == ArmyCategory::artillery || attacker.category == ArmyCategory::navy) {
            loss = std::clamp(10 + dealt / 4, 12, 32);
        } else {
            loss = std::clamp(4 + dealt / 8, 4, 12);
        }
        dst_tile.construction_durability = static_cast<std::int8_t>(
            std::max(0, static_cast<int>(dst_tile.construction_durability) - loss));
    } else if (dst_tile.installation >= 0) {
        int wear = 12;
        if (attacker.army_type == 5 || attacker.has_skill_4) {
            wear = 40;
        } else if (attacker.category == ArmyCategory::artillery || attacker.category == ArmyCategory::navy) {
            wear = std::clamp(28 + dealt / 5, 30, 45);
        }
        const int rem = std::max(0, static_cast<int>(dst_tile.installation_durability) - wear);
        if (rem == 0) {
            dst_tile.installation = -1;
            dst_tile.installation_durability = 100;
        } else {
            dst_tile.installation_durability = static_cast<std::int8_t>(rem);
        }
    }
}

bool sim_execute_move(const ClusterContext& ctx, LocalClusterState& st,
                      std::int8_t side, std::int8_t slot, std::int8_t dst_idx) noexcept {
    SimUnit& u = (side == 1)
        ? st.friendlies[static_cast<std::size_t>(slot)]
        : st.enemies[static_cast<std::size_t>(slot)];
    if (!u.alive || u.tile_idx < 0 || dst_idx < 0 || dst_idx >= st.tile_count) return false;
    if (dst_idx == u.tile_idx) return true;
    auto& dst_tile = st.tiles[static_cast<std::size_t>(dst_idx)];
    if (dst_tile.occupant_side != 0) return false;

    const int old_idx = u.tile_idx;
    auto& old_tile = st.tiles[static_cast<std::size_t>(old_idx)];
    old_tile.occupant_side = 0;
    old_tile.occupant_slot = -1;
    if (old_tile.terrain_id == 1 && old_tile.construction_type < 0) {
        old_tile.owner_side = 0;
    }
    sim_update_neighbor_morale(ctx, st, old_idx);

    dst_tile.occupant_side = side;
    dst_tile.occupant_slot = slot;
    if (dst_tile.owner_side != side && (dst_tile.owner_side != 3 || side == 2)) {
        if (dst_tile.terrain_id != 1 || dst_tile.construction_type >= 0) {
            dst_tile.owner_side = side;
        }
    }
    u.tile_idx = dst_idx;
    u.movement = 0;
    sim_update_neighbor_morale(ctx, st, dst_idx);
    return true;
}

struct SimAttackOutcome {
    bool executed = false;
    int dealt = 0;
    int taken = 0;
    bool defender_died = false;
    bool attacker_died = false;
    bool blitz_triggered = false;
    int friendly_splash_damage = 0;
    int enemy_splash_damage = 0;
    int durability_tiers_breached = 0;
};

SimAttackOutcome sim_execute_attack(const ClusterContext& ctx, LocalClusterState& st,
                                    std::int8_t atk_side, std::int8_t atk_slot,
                                    std::int8_t dst_idx) noexcept {
    SimAttackOutcome out{};
    SimUnit& atk = (atk_side == 1)
        ? st.friendlies[static_cast<std::size_t>(atk_slot)]
        : st.enemies[static_cast<std::size_t>(atk_slot)];
    if (!atk.alive || atk.tile_idx < 0 || atk.attack_blocked || atk.fort_cooldown > 0 || atk.morale == -3) {
        return out;
    }
    if (dst_idx < 0 || dst_idx >= st.tile_count) return out;
    auto& dst_tile = st.tiles[static_cast<std::size_t>(dst_idx)];
    const std::int8_t expected_def_side = (atk_side == 1) ? std::int8_t{2} : std::int8_t{1};
    if (dst_tile.occupant_side != expected_def_side || dst_tile.occupant_slot < 0) return out;

    SimUnit& def = (expected_def_side == 1)
        ? st.friendlies[static_cast<std::size_t>(dst_tile.occupant_slot)]
        : st.enemies[static_cast<std::size_t>(dst_tile.occupant_slot)];
    if (!def.alive) return out;

    const int src_idx = atk.tile_idx;
    const int d = ctx.grid.distance(st.tiles[static_cast<std::size_t>(src_idx)].world_tile, dst_tile.world_tile);
    if (d < atk.min_range || d > atk.max_range) return out;

    out.executed = true;
    const int dealt_raw = sim_expected_one_way_damage(ctx, st, src_idx, dst_idx, atk, def, atk_side, expected_def_side, false);
    int taken_raw = 0;
    if (sim_counterattack_eligible(ctx, st, src_idx, dst_idx, atk, def)) {
        taken_raw = sim_expected_one_way_damage(ctx, st, dst_idx, src_idx, def, atk, expected_def_side, atk_side, true);
    }

    // Rocket splash (type == 13): exact splash tile and 40% damage from attack_action.cpp:78-85, 254-262.
    int splash_local_idx = -1;
    int splash_dmg = 0;
    if (atk.army_type == 13) {
        const int splash_world = rocket_splash_tile(ctx.grid,
            st.tiles[static_cast<std::size_t>(src_idx)].world_tile, dst_tile.world_tile);
        splash_local_idx = ctx.tile_map.find(splash_world);
        if (splash_local_idx >= 0) {
            const auto& sp_tile = st.tiles[static_cast<std::size_t>(splash_local_idx)];
            if (sp_tile.occupant_side == 1 || sp_tile.occupant_side == 2) {
                const SimUnit& sp_u = (sp_tile.occupant_side == 1)
                    ? st.friendlies[static_cast<std::size_t>(sp_tile.occupant_slot)]
                    : st.enemies[static_cast<std::size_t>(sp_tile.occupant_slot)];
                if (sp_u.alive) {
                    const int sp_raw = sim_expected_one_way_damage(
                        ctx, st, src_idx, splash_local_idx, atk, sp_u, atk_side, sp_tile.occupant_side, false);
                    splash_dmg = rocket_splash_damage(sp_raw);
                }
            }
        }
    }

    // Apply counterattack to attacker first (matching attack_action.cpp:113-116).
    out.taken = std::min(static_cast<int>(atk.strength), taken_raw);
    atk.strength = static_cast<std::int16_t>(std::max(0, static_cast<int>(atk.strength) - taken_raw));
    if (atk.strength <= 0) {
        atk.alive = false;
        out.attacker_died = true;
        auto& src_tile = st.tiles[static_cast<std::size_t>(src_idx)];
        src_tile.occupant_side = 0;
        src_tile.occupant_slot = -1;
        atk.tile_idx = -1;
        sim_update_neighbor_morale(ctx, st, src_idx);
    }

    // Track durability tier breach before & after wear.
    const int c_dur_before = dst_tile.construction_type >= 0 ? static_cast<int>(dst_tile.construction_durability) : -1;
    const int i_dur_before = (dst_tile.construction_type < 0 && dst_tile.installation >= 0)
        ? static_cast<int>(dst_tile.installation_durability) : -1;

    out.dealt = std::min(static_cast<int>(def.strength), dealt_raw);
    def.strength = static_cast<std::int16_t>(std::max(0, static_cast<int>(def.strength) - dealt_raw));
    if (def.strength <= 0) {
        def.alive = false;
        out.defender_died = true;
        dst_tile.occupant_side = 0;
        dst_tile.occupant_slot = -1;
        def.tile_idx = -1;
        sim_update_neighbor_morale(ctx, st, dst_idx);
    }

    sim_apply_structure_wear(ctx, dst_tile, atk, dealt_raw);
    if (c_dur_before >= 0) {
        const int after = dst_tile.construction_durability;
        if ((c_dur_before >= 70 && after < 70) || (c_dur_before >= 30 && after < 30)) {
            ++out.durability_tiers_breached;
        }
    } else if (i_dur_before >= 0) {
        const int after = dst_tile.installation >= 0 ? static_cast<int>(dst_tile.installation_durability) : 0;
        if ((i_dur_before >= 70 && after < 70) || (i_dur_before >= 30 && after < 30)) {
            ++out.durability_tiers_breached;
        }
    }

    // Exact cavalry blitz overrun rule (attack_action.cpp:188-191):
    // Kill without dying on cavalry preserves !attack_blocked and remaining movement!
    if (!out.attacker_died) {
        if (out.defender_died && atk.category == ArmyCategory::cavalry) {
            out.blitz_triggered = true;
        } else {
            atk.attack_blocked = true;
            atk.movement = 0;
        }
    }

    // Apply rocket splash damage if applicable.
    if (splash_local_idx >= 0 && splash_dmg > 0) {
        auto& sp_tile = st.tiles[static_cast<std::size_t>(splash_local_idx)];
        if (sp_tile.occupant_side == 1 || sp_tile.occupant_side == 2) {
            SimUnit& sp_u = (sp_tile.occupant_side == 1)
                ? st.friendlies[static_cast<std::size_t>(sp_tile.occupant_slot)]
                : st.enemies[static_cast<std::size_t>(sp_tile.occupant_slot)];
            if (sp_u.alive) {
                const int eff = std::min(static_cast<int>(sp_u.strength), splash_dmg);
                if (sp_tile.occupant_side == 1) out.friendly_splash_damage += eff;
                else out.enemy_splash_damage += eff;
                sp_u.strength = static_cast<std::int16_t>(std::max(0, static_cast<int>(sp_u.strength) - splash_dmg));
                if (sp_u.strength <= 0) {
                    sp_u.alive = false;
                    sp_tile.occupant_side = 0;
                    sp_tile.occupant_slot = -1;
                    sp_u.tile_idx = -1;
                    sim_update_neighbor_morale(ctx, st, splash_local_idx);
                }
                sim_apply_structure_wear(ctx, sp_tile, atk, splash_dmg);
            }
        }
    }

    return out;
}

// Fast stack-allocated BFS reachability inside LocalClusterState for Ply-2 & Ply-3 (ZERO heap allocs!).
int sim_reachable_vacant_tiles(const ClusterContext& ctx, const LocalClusterState& st,
                               const SimUnit& u, std::int8_t mover_side,
                               std::array<std::int8_t, kMaxClusterTiles>& out_tiles) noexcept {
    int count = 0;
    if (!u.alive || u.tile_idx < 0 || u.movement <= 0 || u.morale == -3) return 0;
    const std::int8_t start_idx = u.tile_idx;
    const bool start_sea = st.tiles[static_cast<std::size_t>(start_idx)].terrain_id == 1;
    const int budget = (u.transported && start_sea) ? 2 : static_cast<int>(u.movement);
    if (budget <= 0) return 0;

    std::array<std::int16_t, kMaxClusterTiles> best_rem;
    best_rem.fill(-1);
    std::array<std::uint8_t, kMaxClusterTiles> in_queue{};
    std::array<std::int8_t, kMaxClusterTiles> queue{};
    int q_head = 0;
    int q_tail = 0;

    best_rem[static_cast<std::size_t>(start_idx)] = static_cast<std::int16_t>(budget);
    queue[static_cast<std::size_t>(q_tail++)] = start_idx;
    in_queue[static_cast<std::size_t>(start_idx)] = 1;

    while (q_head != q_tail) {
        const std::int8_t cur = queue[static_cast<std::size_t>(q_head)];
        q_head = (q_head + 1) % kMaxClusterTiles;
        in_queue[static_cast<std::size_t>(cur)] = 0;

        const int cur_rem = best_rem[static_cast<std::size_t>(cur)];
        if (cur_rem <= 0 && cur != start_idx) continue;

        const auto& cur_tile = st.tiles[static_cast<std::size_t>(cur)];
        const bool cur_sea = (cur_tile.terrain_id == 1);

        for (int dir = 0; dir < 6; ++dir) {
            const std::int8_t nxt = cur_tile.nbr[static_cast<std::size_t>(dir)];
            if (nxt < 0) continue;
            const auto& nt = st.tiles[static_cast<std::size_t>(nxt)];

            // Exact unit blocking rule (movement.cpp:39-42): cannot pass through opposing units.
            if (nt.occupant_side != 0) {
                const bool can_pass = (mover_side == 1)
                    ? (nt.occupant_side == 1 || nt.occupant_side == 3)
                    : (nt.occupant_side == 2);
                if (!can_pass) continue;
            }

            const int entry = (dir + 3) % 6;
            int cost = -1;
            if (nt.terrain_id == 1) {
                if ((nt.sea_blocked_edges & static_cast<std::uint8_t>(1u << entry)) != 0) continue;
                cost = (u.category == ArmyCategory::navy || u.transported) ? 1 : -1;
            } else {
                if (u.category == ArmyCategory::navy) continue;
                int fort_delay = 0;
                if (ctx.dynamic_battlefield && nt.installation >= 0 && nt.installation_durability >= 30) {
                    const bool hostile_fort = (mover_side == 1)
                        ? (nt.owner_side == 2)
                        : (nt.owner_side == 1 || nt.owner_side == 3);
                    if (hostile_fort) {
                        if (nt.installation_durability >= 70) {
                            fort_delay = sim_is_trench_or_bunker(nt.installation) ? 3 : 2;
                        } else {
                            fort_delay = 1;
                        }
                    }
                }
                const int base = (u.category == ArmyCategory::infantry || u.geography)
                    ? ctx.inf_move_cost
                    : static_cast<int>(nt.move_cost);
                cost = base + fort_delay;
            }
            if (cost < 0) continue;
            if (u.transported && cur_sea != (nt.terrain_id == 1)) cost = budget;
            if ((nt.river_edges & static_cast<std::uint8_t>(1u << entry)) != 0 &&
                (nt.bridge_edges & static_cast<std::uint8_t>(1u << entry)) == 0) {
                cost = budget;
            }
            if (cost > cur_rem && (cur_rem <= 0 || cur != start_idx)) continue;

            const int rem = std::max(0, cur_rem - cost);
            if (rem > best_rem[static_cast<std::size_t>(nxt)]) {
                best_rem[static_cast<std::size_t>(nxt)] = static_cast<std::int16_t>(rem);
                if (!in_queue[static_cast<std::size_t>(nxt)]) {
                    queue[static_cast<std::size_t>(q_tail)] = nxt;
                    q_tail = (q_tail + 1) % kMaxClusterTiles;
                    in_queue[static_cast<std::size_t>(nxt)] = 1;
                }
            }
        }
    }

    for (int i = 0; i < st.tile_count; ++i) {
        if (i != start_idx && best_rem[static_cast<std::size_t>(i)] >= 0 &&
            st.tiles[static_cast<std::size_t>(i)].occupant_side == 0) {
            out_tiles[static_cast<std::size_t>(count++)] = static_cast<std::int8_t>(i);
        }
    }
    return count;
}

int unit_kill_value(const SimUnit& u) noexcept {
    int val = 48 + static_cast<int>(u.max_strength) / 5;
    if (u.has_commander) val += 65;
    if (u.is_objective) val += 200;
    if (u.category == ArmyCategory::artillery || u.category == ArmyCategory::navy) val += 28;
    return val;
}

// -----------------------------------------------------------------------------
// Paper #4 Genome & Evaluation (Ply-1, Ply-2 Opponent Counter-Turn, Ply-3 Turn-2 Continuation)
// -----------------------------------------------------------------------------

struct OepGenome {
    std::array<std::int8_t, kMaxClusterFriendly> order{};
    std::array<std::int8_t, kMaxClusterFriendly> action_idx{};
    std::array<std::int8_t, kMaxClusterFriendly> blitz_idx{};
    int ply1_score = std::numeric_limits<int>::min();
    int ply2_delta = 0;
    int ply3_gain = 0;
    int total_score = std::numeric_limits<int>::min();
    bool has_ply2 = false;
    bool has_ply3 = false;
    std::uint64_t signature = 0;
};

std::uint64_t compute_genome_signature(const OepGenome& g, int n_units) noexcept {
    SplitMix64 h;
    for (int i = 0; i < n_units; ++i) {
        h.mix(static_cast<std::uint64_t>(g.order[static_cast<std::size_t>(i)] & 0xff) |
              (static_cast<std::uint64_t>(g.action_idx[static_cast<std::size_t>(i)] & 0xff) << 8) |
              (static_cast<std::uint64_t>(g.blitz_idx[static_cast<std::size_t>(i)] & 0xff) << 16));
    }
    return h.state;
}

struct Ply1SimMetrics {
    int score = 0;
    int friendly_splash_pen = 0;
    int durability_tiers_breached = 0;
    int blitz_kills = 0;
    int illegal_wait_degrades = 0;
};

Ply1SimMetrics simulate_ply1_genome(const ClusterContext& ctx, const OepGenome& g,
                                    LocalClusterState& out_state) noexcept {
    out_state = ctx.initial_state;
    Ply1SimMetrics m{};
    const int n = out_state.friendly_count;

    for (int step = 0; step < n; ++step) {
        const std::int8_t u_slot = g.order[static_cast<std::size_t>(step)];
        if (u_slot < 0 || u_slot >= n) continue;
        auto& u = out_state.friendlies[static_cast<std::size_t>(u_slot)];
        if (!u.alive || u.tile_idx < 0) continue;

        const int a_cnt = ctx.action_counts[static_cast<std::size_t>(u_slot)];
        const int a_idx = std::clamp<int>(g.action_idx[static_cast<std::size_t>(u_slot)], 0, std::max(0, a_cnt - 1));
        const auto& act = ctx.actions[static_cast<std::size_t>(u_slot)][static_cast<std::size_t>(a_idx)];

        if (act.kind == OepActionKind::wait) {
            continue;
        }

        auto check_via_clear = [&]() -> bool {
            if (act.via_tile_idx < 0) return true;
            return out_state.tiles[static_cast<std::size_t>(act.via_tile_idx)].occupant_side != 2;
        };

        if (act.kind == OepActionKind::move_only) {
            if (!check_via_clear() ||
                !sim_execute_move(ctx, out_state, 1, u_slot, act.landing_idx)) {
                ++m.illegal_wait_degrades;
            }
            continue;
        }

        if (act.kind == OepActionKind::move_attack) {
            if (!check_via_clear() ||
                !sim_execute_move(ctx, out_state, 1, u_slot, act.landing_idx)) {
                ++m.illegal_wait_degrades;
                continue;
            }
        }

        // Execute attack (either attack_only or post-move attack of move_attack).
        const auto res = sim_execute_attack(ctx, out_state, 1, u_slot, act.target_idx);
        if (!res.executed) {
            ++m.illegal_wait_degrades;
            continue;
        }
        m.durability_tiers_breached += res.durability_tiers_breached;
        m.friendly_splash_pen += res.friendly_splash_damage * 3;

        // Exact Cavalry Blitz follow-up (attack_action.cpp:188-191):
        // If stationary attack_only killed enemy, movement is still > 0 AND !attack_blocked!
        // If move_attack killed enemy, movement == 0 but !attack_blocked allows a 2nd attack!
        if (res.blitz_triggered && u.alive) {
            ++m.blitz_kills;
            const int b_cnt = ctx.blitz_counts[static_cast<std::size_t>(u_slot)];
            if (b_cnt > 1) {
                const int b_sel = std::clamp<int>(g.blitz_idx[static_cast<std::size_t>(u_slot)], 0, b_cnt - 1);
                const auto& bopt = ctx.blitz_options[static_cast<std::size_t>(u_slot)][static_cast<std::size_t>(b_sel)];
                if (bopt.kind == OepActionKind::move_only && u.movement > 0) {
                    (void)sim_execute_move(ctx, out_state, 1, u_slot, bopt.dest_idx);
                } else if (bopt.kind == OepActionKind::attack_only && !u.attack_blocked) {
                    const auto bres = sim_execute_attack(ctx, out_state, 1, u_slot, bopt.dest_idx);
                    if (bres.executed) {
                        m.durability_tiers_breached += bres.durability_tiers_breached;
                        m.friendly_splash_pen += bres.friendly_splash_damage * 3;
                    }
                }
            }
        }
    }

    // Score S_0 -> S_1 using DoctrineWeightProfile.
    const auto& s0 = ctx.initial_state;
    const auto& s1 = out_state;
    double score = objective_value(ctx, s1) - objective_value(ctx, s0);

    // 1. Material & casualties.
    for (int e = 0; e < s1.enemy_count; ++e) {
        const auto& e0 = s0.enemies[static_cast<std::size_t>(e)];
        const auto& e1 = s1.enemies[static_cast<std::size_t>(e)];
        const int dmg = std::max(0, static_cast<int>(e0.strength) - static_cast<int>(e1.strength));
        score += static_cast<double>(dmg) * 1.25 * ctx.w_off;
        if (e0.alive && !e1.alive) {
            score += static_cast<double>(unit_kill_value(e0)) * ctx.w_off;
        } else if (e1.alive) {
            if (e1.morale_situation > e0.morale_situation) {
                score += static_cast<double>((e1.morale_situation - e0.morale_situation) * 18) * ctx.w_flank;
            }
        }
    }
    for (int f = 0; f < s1.friendly_count; ++f) {
        const auto& f0 = s0.friendlies[static_cast<std::size_t>(f)];
        const auto& f1 = s1.friendlies[static_cast<std::size_t>(f)];
        const int lost = std::max(0, static_cast<int>(f0.strength) - static_cast<int>(f1.strength));
        double loss_mult = 1.20 * ctx.w_def;
        if (preserving_force(ctx) && vulnerable_corps(f0)) loss_mult *= 1.45;
        if (f0.strength * 3 <= f0.max_strength) loss_mult *= 1.30;
        score -= static_cast<double>(lost) * loss_mult;
        if (f0.alive && !f1.alive) {
            score -= static_cast<double>(unit_kill_value(f0) + 12) * ctx.w_def;
            if (f0.has_commander) score -= 50.0 * ctx.w_def;
        }
    }

    // 2. City / port / objective control & durability breaches.
    for (int i = 0; i < s1.tile_count; ++i) {
        const auto& t0 = s0.tiles[static_cast<std::size_t>(i)];
        const auto& t1 = s1.tiles[static_cast<std::size_t>(i)];
        if (t0.city_value > 0) {
            if (t0.owner_side == 2 && t1.owner_side == 1) {
                double cap_bonus = static_cast<double>(t0.city_value) * ctx.w_off;
                if (t0.is_coastal && t1.occupant_side == 1 &&
                    s1.friendlies[static_cast<std::size_t>(t1.occupant_slot)].transported) {
                    cap_bonus *= (0.75 + 0.25 * ctx.w_amph);
                }
                score += cap_bonus;
            }
            // Penalize vacating a threatened own city/objective unless a friendly unit occupies it in S_1.
            if (t0.initially_threatened_own_site && t0.occupant_side == 1 && t1.occupant_side != 1) {
                score -= static_cast<double>(std::max(140, static_cast<int>(t0.city_value))) * ctx.w_def;
            }
        }
        // Durability drop on still-hostile cities/forts under dynamic_battlefield.
        if (ctx.dynamic_battlefield && t1.owner_side == 2) {
            // Offshore fire into an unrelated inland garrison cannot finish a breach
            // without a landing force. Its actual casualties still count in full.
            const double siege = ctx.mission_weight > 0 && !ctx.has_assault_corps &&
                t1.terrain_id != 1 && i != ctx.objective_idx ? 0.25 * ctx.w_siege : ctx.w_siege;
            if (t0.construction_type >= 0 && t1.construction_durability < t0.construction_durability) {
                score += static_cast<double>(t0.construction_durability - t1.construction_durability) * 0.45 * siege;
            }
            if (t0.installation >= 0) {
                const int d1 = t1.installation >= 0 ? static_cast<int>(t1.installation_durability) : 0;
                if (d1 < t0.installation_durability) {
                    score += static_cast<double>(t0.installation_durability - d1) * 0.30 * siege;
                }
            }
        }
    }
    score += static_cast<double>(m.durability_tiers_breached * 24) * ctx.w_siege;
    score += static_cast<double>(m.blitz_kills * 16) * ctx.w_off;
    score -= static_cast<double>(m.friendly_splash_pen);

    // 3. Positional quality (envelopment, trenches, chokepoints, screens, supply, directive, epistemic danger).
    for (int f = 0; f < s1.friendly_count; ++f) {
        const auto& f0 = s0.friendlies[static_cast<std::size_t>(f)];
        const auto& f1 = s1.friendlies[static_cast<std::size_t>(f)];
        if (!f1.alive || f1.tile_idx < 0) continue;
        const auto& t1 = s1.tiles[static_cast<std::size_t>(f1.tile_idx)];
        const auto& t0 = s0.tiles[static_cast<std::size_t>(f0.start_tile_idx)];

        if (f1.morale_situation == 1) score -= 18.0 * ctx.w_def;
        else if (f1.morale_situation == 2) score -= 42.0 * ctx.w_def;

        if (t1.fire > 0) score -= 18.0 * t1.fire;

        if (ctx.dynamic_battlefield && f1.category != ArmyCategory::navy && f1.category != ArmyCategory::fort) {
            if (t1.installation >= 0 && t1.installation_durability >= 30 &&
                (t1.owner_side == 1 || t1.owner_side == 3)) {
                score += (sim_is_connected_trench(ctx, s1, f1.tile_idx) ? 12.0 : 6.0) * ctx.w_def;
            }
            if (t1.choke_val >= 8 && t1.choke_val > t0.choke_val) {
                score += static_cast<double>(t1.choke_val) * 0.65 * ctx.w_def;
            }
        }

        // Artillery local screen check (moderate weight in Ply-1; Ply-2 resolves true multi-hex cavalry threat).
        if (ctx.dynamic_battlefield && f1.category == ArmyCategory::artillery) {
            int adj_screen = (sim_is_trench_or_bunker(t1.installation) && t1.installation_durability >= 30) ? 1 : 0;
            int adj_foe_melee = 0;
            for (int nb : t1.nbr) {
                if (nb < 0) continue;
                const auto& nt = s1.tiles[static_cast<std::size_t>(nb)];
                if (nt.occupant_side == 1) {
                    const auto cat = s1.friendlies[static_cast<std::size_t>(nt.occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) ++adj_screen;
                } else if (nt.occupant_side == 3) {
                    const auto cat = s1.static_allies[static_cast<std::size_t>(nt.occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) ++adj_screen;
                } else if (nt.occupant_side == 2) {
                    const auto cat = s1.enemies[static_cast<std::size_t>(nt.occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) ++adj_foe_melee;
                }
            }
            if (adj_foe_melee > 0 && adj_screen == 0) score -= 14.0 * ctx.w_def;
            else if (adj_foe_melee == 0 && adj_screen >= 1) score += 8.0 * ctx.w_def;
        }

        // Wounded shelter & supply recovery.
        const bool wounded = static_cast<int>(f1.strength) * 100 <= static_cast<int>(f1.max_strength) * 40;
        if (wounded && t1.fire == 0 && (t1.owner_side == 1 || t1.owner_side == 3)) {
            const int rec = std::min(static_cast<int>(f1.max_strength - f1.strength), static_cast<int>(t1.supply_value));
            score += static_cast<double>(rec) * 1.4 * ctx.w_def;
            // Reward wounded unit moving away from adjacent enemies.
            int adj_e0 = 0, adj_e1 = 0;
            for (int d = 0; d < 6; ++d) {
                if (sim_dir_has_enemy_unit(s0, f0.start_tile_idx, d, 1)) ++adj_e0;
                if (sim_dir_has_enemy_unit(s1, f1.tile_idx, d, 1)) ++adj_e1;
            }
            if (adj_e1 < adj_e0) score += static_cast<double>((adj_e0 - adj_e1) * 14) * ctx.w_def;
        }

        // Directive advance progress.
        if (ctx.mission_weight > 0) {
            score += mission_progress(ctx, f0, f0.start_tile_idx, f1.tile_idx);
            if (preserving_force(ctx) && vulnerable_corps(f0) && t1.owner_side != 2) {
                score += std::min(15, static_cast<int>(t1.supply_value)) * ctx.w_def;
            }
        } else if (ctx.directive_target >= 0 && f1.tile_idx != f0.start_tile_idx) {
            const int d0 = ctx.order_distance[static_cast<std::size_t>(f0.start_tile_idx)];
            const int d1 = ctx.order_distance[static_cast<std::size_t>(f1.tile_idx)];
            if (d0 <= 16 && d1 < d0) {
                score += static_cast<double>((d0 - d1) * 6) * ctx.w_off;
            }
        }

        // Economy-of-motion tie-breaker: when stationary standoff fire achieves the exact same
        // tactical outcome as shifting sideways to an identical open tile, prefer stationary fire.
        if (f1.tile_idx != f0.start_tile_idx && t1.city_value == 0 && t1.installation < 0 && t1.choke_val < 8) {
            score -= 2.0;
        }

        // Epistemic unseen-contact danger (never leaks hidden truth).
        for (int ep = 0; ep < ctx.epistemic_threat_count; ++ep) {
            const auto& et = ctx.epistemic_threats[static_cast<std::size_t>(ep)];
            const int d = ctx.grid.distance(t1.world_tile, et.tile);
            if (d >= et.min_range && d <= et.max_range) {
                score -= (8.0 * static_cast<double>(et.prob_permille) / 1000.0) * ctx.w_def;
            }
        }
    }

    // Small penalty for degraded/illegal moves so evolution strongly favors valid execution order.
    score -= static_cast<double>(m.illegal_wait_degrades * 6);

    m.score = static_cast<int>(std::lround(score));
    return m;
}

// -----------------------------------------------------------------------------
// Paper #5 — Ply-2 Opponent Counter-Turn Rollout (S_1 -> S_2)
// -----------------------------------------------------------------------------

bool ply2_has_active_threat(const ClusterContext& ctx, const LocalClusterState& s1) noexcept {
    for (int e = 0; e < s1.enemy_count; ++e) {
        const auto& eu = s1.enemies[static_cast<std::size_t>(e)];
        if (!eu.alive || eu.tile_idx < 0 || eu.morale == -3) continue;
        const int e_world = s1.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile;
        const int reach = (eu.max_movement > 0 ? std::max(1, (static_cast<int>(eu.max_movement) + 1) / 2) : 0) +
                          static_cast<int>(eu.max_range) + 1;
        for (int f = 0; f < s1.friendly_count; ++f) {
            const auto& fu = s1.friendlies[static_cast<std::size_t>(f)];
            if (!fu.alive || fu.tile_idx < 0) continue;
            if (ctx.grid.distance(e_world, s1.tiles[static_cast<std::size_t>(fu.tile_idx)].world_tile) <= reach) {
                return true;
            }
        }
        for (int i = 0; i < s1.tile_count; ++i) {
            const auto& t = s1.tiles[static_cast<std::size_t>(i)];
            if (t.city_value > 0 && t.owner_side == 1 && ctx.grid.distance(e_world, t.world_tile) <= reach) {
                return true;
            }
        }
    }
    return false;
}

bool ply3_has_continuation_opportunity(const ClusterContext& ctx, const LocalClusterState& s2) noexcept {
    int alive_friendly = 0;
    for (int f = 0; f < s2.friendly_count; ++f) {
        if (s2.friendlies[static_cast<std::size_t>(f)].alive) ++alive_friendly;
    }
    for (int sf = 0; sf < s2.spent_friendly_count; ++sf) {
        if (s2.spent_friendlies[static_cast<std::size_t>(sf)].alive) ++alive_friendly;
    }
    if (alive_friendly == 0) return false;
    for (int e = 0; e < s2.enemy_count; ++e) {
        if (s2.enemies[static_cast<std::size_t>(e)].alive) return true;
    }
    for (int i = 0; i < s2.tile_count; ++i) {
        const auto& t = s2.tiles[static_cast<std::size_t>(i)];
        if (t.city_value > 0 && t.owner_side == 2) {
            for (int f = 0; f < s2.friendly_count; ++f) {
                const auto& fu = s2.friendlies[static_cast<std::size_t>(f)];
                if (!fu.alive || fu.tile_idx < 0) continue;
                if (ctx.grid.distance(s2.tiles[static_cast<std::size_t>(fu.tile_idx)].world_tile, t.world_tile) <= 4) {
                    return true;
                }
            }
            for (int sf = 0; sf < s2.spent_friendly_count; ++sf) {
                const auto& su = s2.spent_friendlies[static_cast<std::size_t>(sf)];
                if (!su.alive || su.tile_idx < 0) continue;
                if (ctx.grid.distance(s2.tiles[static_cast<std::size_t>(su.tile_idx)].world_tile, t.world_tile) <= 4) {
                    return true;
                }
            }
        }
    }
    return false;
}

int simulate_ply2_opponent_turn(const ClusterContext& ctx, const LocalClusterState& s1,
                                LocalClusterState& s2) noexcept {
    s2 = s1;

    // 1. Refresh surviving enemies for opponent's turn.
    std::array<std::int8_t, kMaxClusterEnemy> enemy_order{};
    int active_enemies = 0;
    for (int e = 0; e < s2.enemy_count; ++e) {
        auto& eu = s2.enemies[static_cast<std::size_t>(e)];
        if (!eu.alive || eu.tile_idx < 0) continue;
        if (eu.fort_cooldown > 0) --eu.fort_cooldown;
        eu.attack_blocked = false;
        eu.movement = (eu.morale == -3 || eu.category == ArmyCategory::fort) ? 0 : eu.max_movement;
        if (eu.morale != -3) {
            enemy_order[static_cast<std::size_t>(active_enemies++)] = static_cast<std::int8_t>(e);
        }
    }

    // Order enemies: standoff artillery/navy first -> high-power melee/cavalry finishers -> city recapturers.
    std::sort(enemy_order.begin(), enemy_order.begin() + active_enemies,
              [&](std::int8_t a, std::int8_t b) {
                  const auto& ua = s2.enemies[static_cast<std::size_t>(a)];
                  const auto& ub = s2.enemies[static_cast<std::size_t>(b)];
                  auto prio = [](const SimUnit& u) {
                      if (u.category == ArmyCategory::artillery || u.category == ArmyCategory::navy) return 3;
                      if (u.category == ArmyCategory::cavalry) return 2;
                      return 1;
                  };
                  const int pa = prio(ua);
                  const int pb = prio(ub);
                  if (pa != pb) return pa > pb;
                  return ua.strength > ub.strength;
              });

    std::array<std::int8_t, kMaxClusterTiles> reach_buf{};

    // 2. Greedy adversarial enemy actions on S_2.
    for (int oi = 0; oi < active_enemies; ++oi) {
        const std::int8_t eslot = enemy_order[static_cast<std::size_t>(oi)];
        auto& eu = s2.enemies[static_cast<std::size_t>(eslot)];
        if (!eu.alive || eu.tile_idx < 0 || eu.morale == -3) continue;

        const std::int8_t orig_idx = eu.tile_idx;
        const bool hold_own_city = (s2.tiles[static_cast<std::size_t>(orig_idx)].city_value >= 100 &&
                                    s2.tiles[static_cast<std::size_t>(orig_idx)].owner_side == 2);

        int reach_count = 0;
        if (eu.movement > 0 && !hold_own_city) {
            reach_count = sim_reachable_vacant_tiles(ctx, s2, eu, 2, reach_buf);
        }

        // Candidate list: staying at orig_idx plus all reachable vacant tiles.
        int best_score = 0; // Wait = 0
        OepActionKind best_kind = OepActionKind::wait;
        std::int8_t best_land = orig_idx;
        std::int8_t best_tgt = -1;

        auto eval_enemy_shot = [&](std::int8_t from_idx, std::int8_t f_idx, int land_bonus) {
            const auto& ft = s2.tiles[static_cast<std::size_t>(f_idx)];
            if (ft.occupant_side != 1 || ft.occupant_slot < 0) return;
            const auto& fu = s2.friendlies[static_cast<std::size_t>(ft.occupant_slot)];
            if (!fu.alive) return;
            const int d = ctx.grid.distance(s2.tiles[static_cast<std::size_t>(from_idx)].world_tile, ft.world_tile);
            if (d < eu.min_range || d > eu.max_range) return;

            // Temporarily evaluate expected damage from `from_idx`.
            const int dealt = sim_expected_one_way_damage(ctx, s2, from_idx, f_idx, eu, fu, 2, 1, false);
            int counter = 0;
            if (sim_counterattack_eligible(ctx, s2, from_idx, f_idx, eu, fu)) {
                counter = sim_expected_one_way_damage(ctx, s2, f_idx, from_idx, fu, eu, 1, 2, true);
            }
            const int eff_dealt = std::min(static_cast<int>(fu.strength), dealt);
            const int eff_counter = std::min(static_cast<int>(eu.strength), counter);

            int sc = land_bonus + eff_dealt * 2 - eff_counter;
            if (eff_dealt >= fu.strength) {
                sc += unit_kill_value(fu) + 35;
                // Huge priority to kill a weak unit sitting in a city so another enemy (or blitz) recaptures it!
                if (ft.city_value > 0) sc += ft.city_value;
            }
            if (fu.category == ArmyCategory::artillery) sc += 65; // Cavalry/melee raids love exposed artillery!
            if (eff_counter >= eu.strength && eff_dealt < fu.strength) sc -= 80;
            // Bonus if from_idx creates opposed flank on fu.
            if (d == 1) {
                for (int dir = 0; dir < 6; ++dir) {
                    if (ft.nbr[static_cast<std::size_t>(dir)] == from_idx) {
                        const int opp = (dir + 3) % 6;
                        if (sim_dir_has_enemy_unit(s2, f_idx, opp, 1)) sc += 32;
                        break;
                    }
                }
            }
            if (sc > best_score) {
                best_score = sc;
                best_kind = (from_idx == orig_idx) ? OepActionKind::attack_only : OepActionKind::move_attack;
                best_land = from_idx;
                best_tgt = f_idx;
            }
        };

        // 2a. Stationary attacks from orig_idx.
        for (int f = 0; f < s2.friendly_count; ++f) {
            const auto& fu = s2.friendlies[static_cast<std::size_t>(f)];
            if (fu.alive && fu.tile_idx >= 0) eval_enemy_shot(orig_idx, fu.tile_idx, 0);
        }

        // 2b. Moves & move-attacks from reachable vacant tiles.
        for (int ri = 0; ri < reach_count; ++ri) {
            const std::int8_t land = reach_buf[static_cast<std::size_t>(ri)];
            const auto& lt = s2.tiles[static_cast<std::size_t>(land)];
            if (lt.fire > 0) continue;

            int land_bonus = 0;
            if (lt.city_value > 0 && lt.owner_side == 1) {
                land_bonus += lt.city_value + 85; // Recapture our city!
            }
            // Bonus for stepping onto a tile that surrounds or flanks a friendly salient!
            for (int nb : lt.nbr) {
                if (nb < 0) continue;
                const auto& nt = s2.tiles[static_cast<std::size_t>(nb)];
                if (nt.occupant_side != 1) continue;
                for (int dir = 0; dir < 6; ++dir) {
                    if (nt.nbr[static_cast<std::size_t>(dir)] == land) {
                        if (sim_dir_has_enemy_unit(s2, nb, (dir + 3) % 6, 1)) {
                            land_bonus += 38;
                        }
                        break;
                    }
                }
            }
            if (land_bonus > best_score) {
                best_score = land_bonus;
                best_kind = OepActionKind::move_only;
                best_land = land;
                best_tgt = -1;
            }
            for (int f = 0; f < s2.friendly_count; ++f) {
                const auto& fu = s2.friendlies[static_cast<std::size_t>(f)];
                if (fu.alive && fu.tile_idx >= 0) eval_enemy_shot(land, fu.tile_idx, land_bonus);
            }
        }

        if (best_kind == OepActionKind::move_only) {
            (void)sim_execute_move(ctx, s2, 2, eslot, best_land);
        } else if (best_kind == OepActionKind::attack_only) {
            const auto res = sim_execute_attack(ctx, s2, 2, eslot, best_tgt);
            // Enemy cavalry blitz recapture if it killed a unit inside a city!
            if (res.blitz_triggered && eu.alive && eu.movement > 0 && best_tgt >= 0 &&
                s2.tiles[static_cast<std::size_t>(best_tgt)].occupant_side == 0 &&
                s2.tiles[static_cast<std::size_t>(best_tgt)].city_value > 0 &&
                ctx.grid.distance(s2.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile,
                                  s2.tiles[static_cast<std::size_t>(best_tgt)].world_tile) == 1) {
                (void)sim_execute_move(ctx, s2, 2, eslot, best_tgt);
            }
        } else if (best_kind == OepActionKind::move_attack) {
            if (sim_execute_move(ctx, s2, 2, eslot, best_land)) {
                (void)sim_execute_attack(ctx, s2, 2, eslot, best_tgt);
            }
        }
    }

    // 3. Evaluate S_1 -> S_2 delta from friendly perspective.
    double delta = objective_value(ctx, s2) - objective_value(ctx, s1);
    for (int f = 0; f < s2.friendly_count; ++f) {
        const auto& f1 = s1.friendlies[static_cast<std::size_t>(f)];
        const auto& f2 = s2.friendlies[static_cast<std::size_t>(f)];
        if (!f1.alive) continue;
        const int hp_lost = std::max(0, static_cast<int>(f1.strength) - static_cast<int>(f2.strength));
        double loss_weight = 1.35 * ctx.w_def;
        if (preserving_force(ctx) && vulnerable_corps(f1)) loss_weight *= 1.45;
        if (f1.category == ArmyCategory::artillery) loss_weight *= 1.35; // Protect artillery from counter-raids!
        delta -= static_cast<double>(hp_lost) * loss_weight;
        if (!f2.alive) {
            delta -= static_cast<double>(unit_kill_value(f1) + 18) * ctx.w_def;
            if (f1.category == ArmyCategory::artillery) delta -= 55.0 * ctx.w_def;
        } else if (f2.tile_idx >= 0) {
            // Encirclement, opposed flank, and isolated salient supply-cut penalties on S_2.
            if (f2.morale_situation == 2) {
                delta -= 58.0 * ctx.w_def;
            } else if (f2.morale_situation == 1 && f1.morale_situation == 0) {
                delta -= 26.0 * ctx.w_def;
            }
            const auto& ft2 = s2.tiles[static_cast<std::size_t>(f2.tile_idx)];
            int adj_foes = 0;
            int adj_allies = 0;
            for (int d = 0; d < 6; ++d) {
                if (sim_dir_has_enemy_unit(s2, f2.tile_idx, d, 1)) ++adj_foes;
                const int nb = ft2.nbr[static_cast<std::size_t>(d)];
                if (nb >= 0) {
                    const auto occ = s2.tiles[static_cast<std::size_t>(nb)].occupant_side;
                    if (occ == 1 || occ == 3) ++adj_allies;
                } else if ((ft2.ext_friendly_unit_mask & static_cast<std::uint8_t>(1u << d)) != 0) {
                    ++adj_allies;
                }
            }
            if (adj_foes >= 2 && adj_allies == 0 && ft2.city_value == 0) {
                delta -= 36.0 * ctx.w_def; // Isolated salient cut off from friendly support!
            }
            if (f2.category == ArmyCategory::artillery && adj_foes >= 1 && adj_allies == 0) {
                delta -= 35.0 * ctx.w_def; // Unscreened artillery pinned by enemy melee!
            }
        }
    }

    // Credit counterattack damage inflicted on enemies during Ply-2.
    for (int e = 0; e < s2.enemy_count; ++e) {
        const auto& e1 = s1.enemies[static_cast<std::size_t>(e)];
        const auto& e2 = s2.enemies[static_cast<std::size_t>(e)];
        if (!e1.alive) continue;
        const int e_lost = std::max(0, static_cast<int>(e1.strength) - static_cast<int>(e2.strength));
        delta += static_cast<double>(e_lost) * 0.80 * ctx.w_off;
        if (!e2.alive) delta += 42.0 * ctx.w_off;
        if (preserving_force(ctx)) delta += 0.55 * e_lost;
    }

    // Penalize cities/ports/objectives recaptured by opponent during Ply-2!
    for (int i = 0; i < s2.tile_count; ++i) {
        const auto& t1 = s1.tiles[static_cast<std::size_t>(i)];
        const auto& t2 = s2.tiles[static_cast<std::size_t>(i)];
        if (t1.city_value > 0 && t1.owner_side == 1 && t2.owner_side == 2) {
            delta -= static_cast<double>(t1.city_value) * 1.15 * ctx.w_def;
        }
    }

    return static_cast<int>(std::lround(delta));
}

// -----------------------------------------------------------------------------
// Paper #5 — Ply-3 Friendly Turn-2 Continuation Rollout (S_2 -> S_3)
// Rewards Turn-1 siege wall breaches, artillery screening, and amphibious staging!
// -----------------------------------------------------------------------------

int simulate_ply3_friendly_continuation(const ClusterContext& ctx, const LocalClusterState& s2) noexcept {
    LocalClusterState s3 = s2;

    // Promote nearby already-spent friendly units so they refresh & contribute on Turn 2 (e.g. siege artillery 2nd salvo!).
    for (int sf = 0; sf < s3.spent_friendly_count && s3.friendly_count < kMaxClusterFriendly; ++sf) {
        const auto& su = s3.spent_friendlies[static_cast<std::size_t>(sf)];
        if (!su.alive || su.tile_idx < 0 || su.tile_idx >= s3.tile_count) continue;
        auto& tile = s3.tiles[static_cast<std::size_t>(su.tile_idx)];
        if (tile.occupant_side != 3) continue;
        const int new_slot = s3.friendly_count++;
        tile.occupant_side = 1;
        tile.occupant_slot = static_cast<std::int8_t>(new_slot);
        s3.friendlies[static_cast<std::size_t>(new_slot)] = su;
    }

    std::array<std::int16_t, kMaxClusterFriendly> pre_turn2_hp{};
    std::array<bool, kMaxClusterFriendly> pre_turn2_alive{};
    std::array<std::int8_t, kMaxClusterFriendly> order{};
    int active_f = 0;
    for (int f = 0; f < s3.friendly_count; ++f) {
        auto& fu = s3.friendlies[static_cast<std::size_t>(f)];
        pre_turn2_hp[static_cast<std::size_t>(f)] = fu.strength;
        pre_turn2_alive[static_cast<std::size_t>(f)] = fu.alive;
        if (!fu.alive || fu.tile_idx < 0) continue;
        if (fu.fort_cooldown > 0) --fu.fort_cooldown;
        fu.attack_blocked = false;
        fu.movement = (fu.morale == -3 || fu.category == ArmyCategory::fort || fu.behavior == 3) ? 0 : fu.max_movement;
        if (fu.morale != -3) {
            order[static_cast<std::size_t>(active_f++)] = static_cast<std::int8_t>(f);
        }
    }
    if (active_f == 0) return 0;

    // Napoleonic Turn-2 order: Siege/Artillery/Navy -> Sappers/Infantry -> Cavalry -> Embarked Transports.
    std::sort(order.begin(), order.begin() + active_f, [&](std::int8_t a, std::int8_t b) {
        const auto& ua = s3.friendlies[static_cast<std::size_t>(a)];
        const auto& ub = s3.friendlies[static_cast<std::size_t>(b)];
        auto prio = [](const SimUnit& u) {
            if (u.category == ArmyCategory::artillery || u.category == ArmyCategory::navy) return 4;
            if (u.army_type == 5 || u.has_skill_4) return 3;
            if (u.transported) return 0; // Disembark & occupy AFTER escort clears port!
            if (u.category == ArmyCategory::infantry) return 2;
            return 1;
        };
        const int pa = prio(ua);
        const int pb = prio(ub);
        if (pa != pb) return pa > pb;
        return ua.strength > ub.strength;
    });

    std::array<std::int8_t, kMaxClusterTiles> reach_buf{};
    int ply3_breaches = 0;

    for (int oi = 0; oi < active_f; ++oi) {
        const std::int8_t fslot = order[static_cast<std::size_t>(oi)];
        auto& fu = s3.friendlies[static_cast<std::size_t>(fslot)];
        if (!fu.alive || fu.tile_idx < 0 || fu.morale == -3) continue;

        const std::int8_t orig_idx = fu.tile_idx;
        int reach_count = 0;
        if (fu.movement > 0 && !fu.is_garrison_reserved) {
            reach_count = sim_reachable_vacant_tiles(ctx, s3, fu, 1, reach_buf);
        }

        int best_sc = 0;
        OepActionKind best_kind = OepActionKind::wait;
        std::int8_t best_land = orig_idx;
        std::int8_t best_tgt = -1;

        auto eval_friendly_shot = [&](std::int8_t from_idx, std::int8_t e_idx, int move_bonus) {
            const auto& et = s3.tiles[static_cast<std::size_t>(e_idx)];
            if (et.occupant_side != 2 || et.occupant_slot < 0) return;
            const auto& eu = s3.enemies[static_cast<std::size_t>(et.occupant_slot)];
            if (!eu.alive) return;
            const int d = ctx.grid.distance(s3.tiles[static_cast<std::size_t>(from_idx)].world_tile, et.world_tile);
            if (d < fu.min_range || d > fu.max_range) return;

            const int dealt = sim_expected_one_way_damage(ctx, s3, from_idx, e_idx, fu, eu, 1, 2, false);
            int counter = 0;
            if (sim_counterattack_eligible(ctx, s3, from_idx, e_idx, fu, eu)) {
                counter = sim_expected_one_way_damage(ctx, s3, e_idx, from_idx, eu, fu, 2, 1, true);
            }
            const int eff_dealt = std::min(static_cast<int>(eu.strength), dealt);
            const int eff_counter = std::min(static_cast<int>(fu.strength), counter);

            int sc = move_bonus + static_cast<int>(eff_dealt * 1.4f) - static_cast<int>(eff_counter * 1.25f);
            if (eff_dealt >= eu.strength) {
                sc += unit_kill_value(eu);
                if (et.city_value > 0 && et.owner_side == 2) sc += et.city_value;
            }
            if (eff_counter >= fu.strength && eff_dealt < eu.strength) sc -= 95;
            if ((fu.category == ArmyCategory::artillery || fu.category == ArmyCategory::navy) &&
                et.construction_type >= 0 && et.construction_durability >= 30) {
                sc += 28;
            }
            if (sc > best_sc) {
                best_sc = sc;
                best_kind = (from_idx == orig_idx) ? OepActionKind::attack_only : OepActionKind::move_attack;
                best_land = from_idx;
                best_tgt = e_idx;
            }
        };

        // Stationary attacks first.
        for (int e = 0; e < s3.enemy_count; ++e) {
            const auto& eu = s3.enemies[static_cast<std::size_t>(e)];
            if (eu.alive && eu.tile_idx >= 0) eval_friendly_shot(orig_idx, eu.tile_idx, 0);
        }

        // Vacant hostile city captures & move_attacks.
        for (int ri = 0; ri < reach_count; ++ri) {
            const std::int8_t land = reach_buf[static_cast<std::size_t>(ri)];
            const auto& lt = s3.tiles[static_cast<std::size_t>(land)];
            if (lt.fire > 0) continue;
            int mb = 0;
            if (lt.city_value > 0 && lt.owner_side == 2) {
                mb += lt.city_value + 40;
            }
            if (mb > best_sc) {
                best_sc = mb;
                best_kind = OepActionKind::move_only;
                best_land = land;
                best_tgt = -1;
            }
            for (int e = 0; e < s3.enemy_count; ++e) {
                const auto& eu = s3.enemies[static_cast<std::size_t>(e)];
                if (eu.alive && eu.tile_idx >= 0) eval_friendly_shot(land, eu.tile_idx, mb);
            }
        }

        if (best_kind == OepActionKind::move_only) {
            (void)sim_execute_move(ctx, s3, 1, fslot, best_land);
        } else if (best_kind == OepActionKind::attack_only) {
            const auto res = sim_execute_attack(ctx, s3, 1, fslot, best_tgt);
            ply3_breaches += res.durability_tiers_breached;
            // Cavalry blitz occupation on Turn 2!
            if (res.blitz_triggered && fu.alive && fu.movement > 0 && best_tgt >= 0 &&
                s3.tiles[static_cast<std::size_t>(best_tgt)].occupant_side == 0 &&
                s3.tiles[static_cast<std::size_t>(best_tgt)].city_value > 0 &&
                ctx.grid.distance(s3.tiles[static_cast<std::size_t>(fu.tile_idx)].world_tile,
                                  s3.tiles[static_cast<std::size_t>(best_tgt)].world_tile) == 1) {
                (void)sim_execute_move(ctx, s3, 1, fslot, best_tgt);
            }
        } else if (best_kind == OepActionKind::move_attack) {
            if (sim_execute_move(ctx, s3, 1, fslot, best_land)) {
                const auto res = sim_execute_attack(ctx, s3, 1, fslot, best_tgt);
                ply3_breaches += res.durability_tiers_breached;
            }
        }
    }

    // Compute S_2 -> S_3 continuation gain.
    double gain = objective_value(ctx, s3) - objective_value(ctx, s2);
    for (int e = 0; e < s3.enemy_count; ++e) {
        const auto& e2 = s2.enemies[static_cast<std::size_t>(e)];
        const auto& e3 = s3.enemies[static_cast<std::size_t>(e)];
        if (!e2.alive) continue;
        const int dmg = std::max(0, static_cast<int>(e2.strength) - static_cast<int>(e3.strength));
        gain += static_cast<double>(dmg) * 1.20 * ctx.w_off;
        if (!e3.alive) gain += static_cast<double>(unit_kill_value(e2)) * ctx.w_off;
    }
    for (int f = 0; f < s3.friendly_count; ++f) {
        if (!pre_turn2_alive[static_cast<std::size_t>(f)]) continue;
        const auto& f3 = s3.friendlies[static_cast<std::size_t>(f)];
        const int lost = std::max(0, static_cast<int>(pre_turn2_hp[static_cast<std::size_t>(f)]) - static_cast<int>(f3.strength));
        gain -= static_cast<double>(lost) * 1.25 * ctx.w_def;
        if (!f3.alive) gain -= static_cast<double>(unit_kill_value(f3) + 15) * ctx.w_def;
    }
    for (int i = 0; i < s3.tile_count; ++i) {
        const auto& t2 = s2.tiles[static_cast<std::size_t>(i)];
        const auto& t3 = s3.tiles[static_cast<std::size_t>(i)];
        if (t2.city_value > 0 && t2.owner_side == 2) {
            if (t3.owner_side == 1) {
                gain += static_cast<double>(t2.city_value) * ctx.w_off;
            } else if (t2.occupant_side == 2 && t3.occupant_side == 0) {
                // City garrison cleared on Turn 2 with adjacent surviving friendly ready to walk in!
                bool adj_f = false;
                for (int nb : t3.nbr) {
                    if (nb >= 0 && s3.tiles[static_cast<std::size_t>(nb)].occupant_side == 1) {
                        adj_f = true;
                        break;
                    }
                }
                if (adj_f) gain += static_cast<double>(t2.city_value) * 0.55 * ctx.w_off;
            }
        }
    }
    gain += static_cast<double>(ply3_breaches * 15) * ctx.w_siege;
    return std::max(0, static_cast<int>(std::lround(gain)));
}

void evaluate_flexible_horizon(const ClusterContext& ctx, OepGenome& g,
                               const LocalClusterState& s1,
                               bool allow_flex,
                               OepClusterDiagnostics* diag) noexcept {
    g.ply2_delta = 0;
    g.ply3_gain = 0;
    g.total_score = g.ply1_score;
    if (!allow_flex) return;

    const bool has_ply2 = ply2_has_active_threat(ctx, s1);
    LocalClusterState s2 = s1;
    if (has_ply2) {
        g.ply2_delta = simulate_ply2_opponent_turn(ctx, s1, s2);
        g.has_ply2 = true;
        if (diag) {
            diag->used_flexible_horizon = true;
            ++diag->total_ply2_evals;
        }
    }
    if (ply3_has_continuation_opportunity(ctx, s2)) {
        g.ply3_gain = simulate_ply3_friendly_continuation(ctx, s2);
        g.has_ply3 = true;
        if (diag) {
            diag->used_flexible_horizon = true;
            diag->used_ply3_continuation = true;
            ++diag->total_ply3_evals;
        }
    }
    g.total_score = g.ply1_score
        + static_cast<int>(std::lround(0.85 * static_cast<double>(g.ply2_delta)))
        + static_cast<int>(std::lround(0.45 * static_cast<double>(g.ply3_gain)));
}

// -----------------------------------------------------------------------------
// Cluster Builder & A3N Portfolio Generator
// -----------------------------------------------------------------------------

SimUnit make_sim_unit(const CombatSnapshot& board, const CombatDefinitions& defs,
                      int world_tile, std::int8_t local_idx,
                      const CombatUnitSnapshot& u, int owner_country,
                      bool is_friendly_side, bool garrison_reserved) {
    SimUnit su{};
    const auto& army = defs.armies.at(u.definition_index);
    const std::size_t cat_idx = static_cast<std::size_t>(army.category);
    su.tile_idx = local_idx;
    su.start_tile_idx = local_idx;
    su.strength = static_cast<std::int16_t>(std::clamp(u.strength, 0, 32000));
    su.max_strength = static_cast<std::int16_t>(std::clamp(std::max(1, u.maximum_strength), 1, 32000));
    su.movement = static_cast<std::int16_t>(std::clamp(u.movement, 0, 120));
    su.max_movement = static_cast<std::int16_t>(std::clamp(unit_max_movement_value(defs, u), 0, 120));
    su.morale = static_cast<std::int8_t>(std::clamp(u.morale, -3, 3));
    su.base_morale = static_cast<std::int8_t>(std::clamp(u.base_morale, -3, 3));
    su.morale_duration = static_cast<std::int8_t>(std::clamp(u.morale_duration, 0, 10));
    su.morale_situation = static_cast<std::int8_t>(std::clamp(u.morale_situation, 0, 2));
    // Strict P3 fog safety: in city_industry mode only inspect own country's morale_pressure.
    if (is_friendly_side || !board.city_industry) {
        if (const auto cit = board.countries.find(owner_country); cit != board.countries.end()) {
            su.morale_pressure = static_cast<std::int8_t>(std::clamp(cit->second.morale_pressure, 0, 4));
            if (!board.city_industry && cit->second.ai_controlled) {
                su.is_ai_defense_bonus_active = true;
                su.country_defense_bonus = cit->second.defense_bonus;
            }
        }
    }
    su.fort_cooldown = static_cast<std::int8_t>(std::clamp(u.fort_cooldown, 0, 10));
    su.veteran_level = static_cast<std::int8_t>(std::clamp(u.veteran_level, 0, 10));
    su.grade = static_cast<std::int8_t>(std::clamp(army.grade, 0, 2));
    su.army_type = static_cast<std::int8_t>(std::clamp(army.type, 0, 63));
    su.category = army.category;
    su.weapon = static_cast<std::int8_t>(std::clamp(army.weapon, 0, 5));
    su.min_range = static_cast<std::int8_t>(std::clamp(army.minimum_range, 0, 8));
    su.max_range = static_cast<std::int8_t>(std::clamp(army.maximum_range, 1, 8));

    int min_atk = army.minimum_attack;
    int max_atk = army.maximum_attack;
    if (cat_idx < 3) {
        constexpr std::array<int, 3> min_skills{13, 11, 7};
        constexpr std::array<int, 3> max_skills{12, 10, 8};
        su.has_steady_skill = commander_has_skill(defs, u, min_skills[cat_idx]);
        if (su.has_steady_skill) ++min_atk;
        if (commander_has_skill(defs, u, max_skills[cat_idx])) ++max_atk;
    }
    su.min_attack = static_cast<std::int16_t>(std::clamp(min_atk, 0, 30000));
    su.max_attack = static_cast<std::int16_t>(std::clamp(max_atk, 0, 30000));
    if (u.commander) {
        su.has_commander = true;
        su.cmd_cat_ability = static_cast<std::int16_t>(u.commander->abilities[cat_idx]);
    }
    su.equip_attack = static_cast<std::int16_t>(equipment_bonus_safe(defs, u, 11, army.category));
    su.equip_defense = static_cast<std::int16_t>(equipment_bonus_safe(defs, u, 10, army.category));
    su.aura_attack = static_cast<std::int16_t>(equipment_bonus_safe(defs, u, 14, std::nullopt));
    su.aura_defense = static_cast<std::int16_t>(equipment_bonus_safe(defs, u, 15, std::nullopt));
    su.equipment = u.equipment;
    su.alive = u.strength > 0;
    su.attack_blocked = u.attack_blocked;
    su.transported = u.transported;
    su.is_objective = (u.objective == 1);
    su.use_full_strength_rolls = (army.category == ArmyCategory::infantry && commander_has_skill(defs, u, 15))
                                 || commander_has_item_function(defs, u, 4);
    su.has_skill_3 = commander_has_skill(defs, u, 3);
    su.has_skill_4 = commander_has_skill(defs, u, 4);
    su.has_skill_16 = commander_has_skill(defs, u, 16);
    su.has_skill_17_or_item12 = commander_has_skill(defs, u, 17) || commander_has_item_function(defs, u, 12);
    su.has_skill_22 = commander_has_skill(defs, u, 22);
    su.has_skill_29 = commander_has_skill(defs, u, 29);
    su.has_skill_31 = commander_has_skill(defs, u, 31);
    su.has_skill_32 = commander_has_skill(defs, u, 32);
    su.ignores_terrain = unit_ignores_terrain(defs, u, army.category);
    su.geography = commander_has_skill(defs, u, 1) || commander_has_item_function(defs, u, 0);
    su.is_garrison_reserved = garrison_reserved;
    su.turns_isolated = static_cast<std::int8_t>(std::clamp(u.turns_isolated, 0, 20));
    su.behavior = static_cast<std::int8_t>(std::clamp(u.behavior, 0, 10));
    (void)world_tile;
    return su;
}

void build_unit_portfolio(ClusterContext& ctx, int u_slot,
                          const CombatSnapshot& position,
                          const CombatDefinitions& definitions,
                          int country,
                          std::span<const std::uint8_t> vis,
                          int max_actions,
                          const MovementSearch* cached_reach) {
    auto& st = ctx.initial_state;
    const auto& su = st.friendlies[static_cast<std::size_t>(u_slot)];
    const int src_world = ctx.friendly_world_tiles[static_cast<std::size_t>(u_slot)];
    const std::int8_t src_idx = su.tile_idx;
    const bool can_move = ctx.friendly_can_move[static_cast<std::size_t>(u_slot)];
    const bool can_attack = ctx.friendly_can_attack[static_cast<std::size_t>(u_slot)];
    const bool is_pivotal = (ctx.friendly_tiers[static_cast<std::size_t>(u_slot)] == UnitAbstractionTier::pivotal);

    auto& act_arr = ctx.actions[static_cast<std::size_t>(u_slot)];
    int& act_cnt = ctx.action_counts[static_cast<std::size_t>(u_slot)];
    act_cnt = 0;

    auto add_action = [&](const OepAction& cand) -> bool {
        if (act_cnt >= max_actions) return false;
        for (int i = 0; i < act_cnt; ++i) {
            const auto& ex = act_arr[static_cast<std::size_t>(i)];
            if (ex.kind == cand.kind && ex.landing_idx == cand.landing_idx && ex.target_idx == cand.target_idx) {
                return false;
            }
        }
        act_arr[static_cast<std::size_t>(act_cnt++)] = cand;
        return true;
    };

    // Action 0 is always WAIT (safe anchor / hold walls / screen).
    add_action(OepAction{OepActionKind::wait, src_idx, -1, -1, -1, false, false, false, false, false, false, 0});

    // Helper: fast local heuristic prior for an attack from `land_idx` against enemy slot `es`.
    auto score_attack_prior = [&](std::int8_t land_idx, int es, bool& out_pincer, bool& out_standoff) -> int {
        const auto& eu = st.enemies[static_cast<std::size_t>(es)];
        const auto& et = st.tiles[static_cast<std::size_t>(eu.tile_idx)];
        const auto& lt = st.tiles[static_cast<std::size_t>(land_idx)];
        const int d = ctx.grid.distance(lt.world_tile, et.world_tile);

        const int dealt = sim_expected_one_way_damage(ctx, st, land_idx, eu.tile_idx, su, eu, 1, 2, false);
        int counter = 0;
        if (sim_counterattack_eligible(ctx, st, land_idx, eu.tile_idx, su, eu)) {
            counter = sim_expected_one_way_damage(ctx, st, eu.tile_idx, land_idx, eu, su, 2, 1, true);
        }
        const int eff_dealt = std::min(static_cast<int>(eu.strength), dealt);
        const int eff_counter = std::min(static_cast<int>(su.strength), counter);
        int sc = static_cast<int>(eff_dealt * 1.4f) - static_cast<int>(eff_counter * 1.15f);
        if (ctx.mission_weight > 0 && eu.tile_idx == ctx.objective_idx &&
            (ctx.directive_mission == FrontMission::advance || ctx.directive_mission == FrontMission::restore_supply)) {
            sc += 70 + eff_dealt;
        }
        if (eff_dealt >= eu.strength) {
            sc += unit_kill_value(eu);
            if (su.category == ArmyCategory::cavalry && eff_counter < su.strength) sc += 32;
        }
        if (et.city_value > 0) sc += 30;
        if (ctx.dynamic_battlefield &&
            (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy || su.army_type == 5)) {
            if ((et.construction_type >= 0 && et.construction_durability >= 30) ||
                (et.installation >= 0 && et.installation_durability >= 30)) {
                sc += 28;
            }
        }
        out_pincer = false;
        if (d == 1 && !sim_is_connected_trench(ctx, st, eu.tile_idx)) {
            for (int dir = 0; dir < 6; ++dir) {
                if (et.nbr[static_cast<std::size_t>(dir)] == land_idx) {
                    const int opp = (dir + 3) % 6;
                    const int opp_idx = et.nbr[static_cast<std::size_t>(opp)];
                    if (opp_idx != src_idx &&
                        ((opp_idx >= 0 && (st.tiles[static_cast<std::size_t>(opp_idx)].occupant_side == 1 ||
                                           st.tiles[static_cast<std::size_t>(opp_idx)].occupant_side == 3)) ||
                         (opp_idx < 0 && (et.ext_friendly_unit_mask & static_cast<std::uint8_t>(1u << opp)) != 0))) {
                        out_pincer = true;
                        sc += 22;
                    }
                    break;
                }
            }
        }
        out_standoff = false;
        if ((su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) && d >= 2) {
            out_standoff = true;
            sc += 12;
        }
        return sc;
    };

    // 1. Stationary attack_only candidates (up to 3 for Pivotal, top 1 for Active).
    std::vector<OepAction> attack_only_cands;
    if (can_attack) {
        for (int es = 0; es < st.enemy_count; ++es) {
            const auto& eu = st.enemies[static_cast<std::size_t>(es)];
            if (!eu.alive || eu.tile_idx < 0) continue;
            const int ew = st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile;
            if (!attack_range_allows(position, definitions, src_world, src_world, ew)) continue;
            bool pincer = false, standoff = false;
            const int sc = score_attack_prior(src_idx, es, pincer, standoff);
            attack_only_cands.push_back({
                OepActionKind::attack_only, src_idx, eu.tile_idx, static_cast<std::int8_t>(es),
                -1, false, false, false, false, pincer, standoff, static_cast<std::int16_t>(std::clamp(sc, -30000, 30000))
            });
        }
        std::sort(attack_only_cands.begin(), attack_only_cands.end(), [](const OepAction& a, const OepAction& b) {
            if (a.prior_score != b.prior_score) return a.prior_score > b.prior_score;
            return a.target_idx < b.target_idx;
        });
    }

    // 2. Reachable landings (vacant + swap/unblock friendly-occupied + clearable enemy-occupied!).
    struct CandidateLanding {
        int world_tile = -1;
        std::int8_t local_idx = -1;
        std::int8_t via_idx = -1;
        bool requires_vacant = false;
        bool is_friendly_swap = false;
        bool is_enemy_clear = false;
    };
    std::vector<CandidateLanding> cand_landings;
    auto& vacant_worlds = ctx.legal_vacant_world_landings[static_cast<std::size_t>(u_slot)];
    vacant_worlds.clear();

    if (can_move) {
        MovementSearch local_reach;
        const MovementSearch& reach = cached_reach
            ? *cached_reach
            : (local_reach = query_movement(position, definitions, src_world,
                  {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible}));
        for (int dst_w : reach.destinations) {
            if (position.tiles[static_cast<std::size_t>(dst_w)].unit) continue;
            vacant_worlds.push_back(dst_w);
            const std::int8_t li = ctx.tile_map.find(dst_w);
            if (li >= 0) {
                cand_landings.push_back({dst_w, li, -1, false, false, false});
            }
        }
        // Friendly-occupied reachable nodes (for swap/unblock choreography!).
        for (const auto& node : reach.nodes) {
            if (node.tile == src_world) continue;
            const std::int8_t li = ctx.tile_map.find(node.tile);
            if (li < 0) continue;
            const auto& lt = st.tiles[static_cast<std::size_t>(li)];
            if (lt.occupant_side == 1 && ctx.friendly_can_move[static_cast<std::size_t>(lt.occupant_slot)]) {
                cand_landings.push_back({node.tile, li, -1, true, true, false});
            }
        }
        // Clear->Occupy enemy-occupied tiles (strictly restrict_to_visible + only when a visible enemy sits on a reachable site/choke!).
        if (st.enemy_count > 0) {
            bool has_clearable_target_near = false;
            const int mrad = std::max(1, estimate_move_hex_radius(position, definitions, src_world,
                *position.tiles[static_cast<std::size_t>(src_world)].unit));
            for (int es = 0; es < st.enemy_count; ++es) {
                const auto& eu = st.enemies[static_cast<std::size_t>(es)];
                if (!eu.alive || eu.tile_idx < 0) continue;
                const auto& et = st.tiles[static_cast<std::size_t>(eu.tile_idx)];
                if ((et.city_value > 0 || et.choke_val >= 8 || eu.tile_idx == ctx.objective_idx) &&
                    ctx.grid.distance(src_world, et.world_tile) <= mrad + 1) {
                    has_clearable_target_near = true;
                    break;
                }
            }
            if (has_clearable_target_near) {
                const auto reach_clear = query_movement(position, definitions, src_world,
                    {country, false, -1, vis, MovementVisibilityMode::restrict_to_visible});
                for (const auto& node : reach_clear.nodes) {
                    if (node.tile == src_world) continue;
                    const std::int8_t li = ctx.tile_map.find(node.tile);
                    if (li < 0) continue;
                    const auto& lt = st.tiles[static_cast<std::size_t>(li)];
                    if (lt.occupant_side != 2) continue;
                    const auto path = reach_clear.path_to(node.tile);
                    if (path.size() < 2) continue;
                    int enemy_blockers = 0;
                    std::int8_t via_idx = -1;
                    for (std::size_t pi = 1; pi + 1 < path.size(); ++pi) {
                        const std::int8_t mid = ctx.tile_map.find(path[pi]);
                        if (mid < 0) { enemy_blockers = 99; break; }
                        if (st.tiles[static_cast<std::size_t>(mid)].occupant_side == 2) {
                            ++enemy_blockers;
                            via_idx = mid;
                        }
                    }
                    if (enemy_blockers <= 1) {
                        cand_landings.push_back({node.tile, li, via_idx, true, false, true});
                    }
                }
            }
        }
    }

    // 3. Build diverse move_attack candidates.
    std::vector<OepAction> move_attack_cands;
    if (can_move && can_attack && !cand_landings.empty() && st.enemy_count > 0) {
        for (const auto& cl : cand_landings) {
            if (cl.is_enemy_clear) continue; // Cannot move onto enemy-occupied tile AND attack from it on same move.
            const auto& lt = st.tiles[static_cast<std::size_t>(cl.local_idx)];
            if (lt.fire > 0) continue;
            for (int es = 0; es < st.enemy_count; ++es) {
                const auto& eu = st.enemies[static_cast<std::size_t>(es)];
                if (!eu.alive || eu.tile_idx < 0) continue;
                const int ew = st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile;
                const int d = ctx.grid.distance(cl.world_tile, ew);
                if (d < su.min_range || d > su.max_range) continue;
                bool pincer = false, standoff = false;
                int sc = score_attack_prior(cl.local_idx, es, pincer, standoff);
                if (lt.city_value > 0 && lt.owner_side == 2) sc += lt.city_value / 2;
                if (ctx.dynamic_battlefield && lt.installation >= 0 && lt.installation_durability >= 30 &&
                    (lt.owner_side == 1 || lt.owner_side == 3)) {
                    sc += 10;
                }
                if (cl.is_friendly_swap) sc += 14; // Encourage chokepoint swap-attack diversity!
                move_attack_cands.push_back({
                    OepActionKind::move_attack, cl.local_idx, eu.tile_idx, static_cast<std::int8_t>(es),
                    cl.via_idx, cl.requires_vacant, false, (lt.city_value > 0 && lt.owner_side == 2),
                    false, pincer, standoff, static_cast<std::int16_t>(std::clamp(sc, -30000, 30000))
                });
            }
        }
        std::sort(move_attack_cands.begin(), move_attack_cands.end(), [](const OepAction& a, const OepAction& b) {
            if (a.prior_score != b.prior_score) return a.prior_score > b.prior_score;
            if (a.landing_idx != b.landing_idx) return a.landing_idx < b.landing_idx;
            return a.target_idx < b.target_idx;
        });
    }

    // 4. Build move_only candidates: objective captures (including clear->occupy & swap/unblock),
    //    pincer/screen/advance/amphibious stage, and retreat/shelter/step-aside.
    std::vector<OepAction> obj_move_cands;
    std::optional<OepAction> best_tactical_move;
    int best_tactical_score = std::numeric_limits<int>::min();
    std::optional<OepAction> best_retreat_move;
    int best_retreat_score = std::numeric_limits<int>::min();

    // Check whether this unit is blocking an ally behind it (enables step-aside choreography!).
    bool has_blocked_ally_behind = false;
    for (int f = 0; f < st.friendly_count; ++f) {
        if (f == u_slot || !ctx.friendly_can_move[static_cast<std::size_t>(f)]) continue;
        const auto& other = st.friendlies[static_cast<std::size_t>(f)];
        if (ctx.grid.distance(src_world, st.tiles[static_cast<std::size_t>(other.tile_idx)].world_tile) <= 2 &&
            other.strength > su.strength + 15) {
            has_blocked_ally_behind = true;
            break;
        }
    }

    const auto enemy_threat_reach = [](const SimUnit& eu) -> int {
        const int mv_hex = (eu.max_movement > 0 && eu.category != ArmyCategory::fort)
            ? std::max(1, (static_cast<int>(eu.max_movement) + 1) / 2)
            : 0;
        return std::max(2, mv_hex + static_cast<int>(eu.max_range));
    };

    const int src_choke = st.tiles[static_cast<std::size_t>(src_idx)].choke_val;
    int src_enemy_lanes = 0;
    for (int es = 0; es < st.enemy_count; ++es) {
        const auto& eu = st.enemies[static_cast<std::size_t>(es)];
        const int d = ctx.grid.distance(src_world, st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile);
        if (d <= enemy_threat_reach(eu)) ++src_enemy_lanes;
    }

    for (const auto& cl : cand_landings) {
        const auto& lt = st.tiles[static_cast<std::size_t>(cl.local_idx)];
        if (lt.fire > 0) continue;

        // 4a. Objective / city / chokepoint swap-unblock capture move_only.
        const bool hostile_obj = (lt.city_value > 0 && lt.owner_side == 2);
        const bool swap_choke = cl.is_friendly_swap && (lt.choke_val >= 6 || lt.city_value > 0 || lt.installation >= 0);
        const bool mission_landing = ctx.mission_weight > 0 && cl.local_idx == ctx.objective_idx &&
                                     ctx.directive_mission != FrontMission::regroup;
        if (hostile_obj || cl.is_enemy_clear || swap_choke || mission_landing) {
            int osc = lt.city_value + (cl.is_enemy_clear ? 25 : 40) + (swap_choke ? 45 : 0);
            if (ctx.directive_target >= 0 && cl.world_tile == ctx.directive_target) osc += 80;
            if (su.transported && lt.is_coastal && hostile_obj) osc += 90;
            obj_move_cands.push_back({
                OepActionKind::move_only, cl.local_idx, -1, -1, cl.via_idx,
                cl.requires_vacant, false, true, false, false, false,
                static_cast<std::int16_t>(std::clamp(osc, -30000, 30000))
            });
        }

        if (cl.requires_vacant) continue; // Tactical/retreat moves must be currently vacant.

        // 4b. Tactical screen / pincer-envelopment / directive advance / amphibious offshore stage.
        int tsc = 0;
        bool creates_pincer = false;
        bool is_amph_stage = false;
        bool is_screen = false;

        // Opposite-hex pincer check around any visible cluster enemy.
        for (int es = 0; es < st.enemy_count; ++es) {
            const auto& eu = st.enemies[static_cast<std::size_t>(es)];
            const auto& et = st.tiles[static_cast<std::size_t>(eu.tile_idx)];
            if (ctx.grid.distance(cl.world_tile, et.world_tile) == 1 && !sim_is_connected_trench(ctx, st, eu.tile_idx)) {
                for (int dir = 0; dir < 6; ++dir) {
                    if (et.nbr[static_cast<std::size_t>(dir)] == cl.local_idx) {
                        const int opp = (dir + 3) % 6;
                        const int opp_idx = et.nbr[static_cast<std::size_t>(opp)];
                        if (opp_idx != src_idx &&
                            ((opp_idx >= 0 && (st.tiles[static_cast<std::size_t>(opp_idx)].occupant_side == 1 ||
                                               st.tiles[static_cast<std::size_t>(opp_idx)].occupant_side == 3)) ||
                             (opp_idx < 0 && (et.ext_friendly_unit_mask & static_cast<std::uint8_t>(1u << opp)) != 0))) {
                            creates_pincer = true;
                            tsc += 55;
                        }
                        break;
                    }
                }
            }
        }
        // Artillery screening: melee unit stepping between friendly artillery and hostile cavalry/melee!
        if (su.category == ArmyCategory::infantry || su.category == ArmyCategory::cavalry) {
            bool adj_own_art = false;
            for (int nb : lt.nbr) {
                if (nb >= 0 && st.tiles[static_cast<std::size_t>(nb)].occupant_side == 1 &&
                    st.tiles[static_cast<std::size_t>(nb)].occupant_slot != u_slot &&
                    st.friendlies[static_cast<std::size_t>(st.tiles[static_cast<std::size_t>(nb)].occupant_slot)].category ==
                        ArmyCategory::artillery) {
                    adj_own_art = true;
                    break;
                }
            }
            if (adj_own_art) {
                tsc += 28 + lt.choke_val;
                is_screen = true;
            }
        }
        // Amphibious safe offshore staging hex adjacent to hostile coastal city.
        if ((su.transported || su.category == ArmyCategory::navy) && lt.terrain_id == 1) {
            for (int i = 0; i < st.tile_count; ++i) {
                const auto& ct = st.tiles[static_cast<std::size_t>(i)];
                if (ct.city_value > 0 && ct.owner_side == 2 && ct.is_coastal) {
                    const int d_before = ctx.grid.distance(src_world, ct.world_tile);
                    const int d_after = ctx.grid.distance(cl.world_tile, ct.world_tile);
                    if (d_after == 1 && d_before > 1) {
                        tsc += 48;
                        is_amph_stage = true;
                    } else if (d_after < d_before) {
                        tsc += (d_before - d_after) * 14;
                        is_amph_stage = true;
                    }
                }
            }
        }
        if (ctx.mission_weight > 0) {
            tsc += mission_progress(ctx, su, src_idx, cl.local_idx);
        } else if (ctx.directive_target >= 0) {
            const int d0 = ctx.order_distance[static_cast<std::size_t>(src_idx)];
            const int d1 = ctx.order_distance[static_cast<std::size_t>(cl.local_idx)];
            if (d1 < d0) tsc += (d0 - d1) * 12;
        }
        if (lt.installation >= 0 && lt.installation_durability >= 30 && (lt.owner_side == 1 || lt.owner_side == 3)) {
            tsc += 16;
        }
        if (lt.choke_val >= 8) tsc += lt.choke_val;

        if (tsc > best_tactical_score) {
            best_tactical_score = tsc;
            best_tactical_move = OepAction{
                OepActionKind::move_only, cl.local_idx, -1, -1, -1, false,
                false, false, is_amph_stage, creates_pincer, is_screen,
                static_cast<std::int16_t>(std::clamp(tsc, -30000, 30000))
            };
        }

        // 4c. Retreat / supply shelter / safe step-aside (crucial for wounded choke unblock & artillery safety!).
        int lanes = 0;
        int min_foe_d = 99;
        for (int es = 0; es < st.enemy_count; ++es) {
            const auto& eu = st.enemies[static_cast<std::size_t>(es)];
            const int d = ctx.grid.distance(cl.world_tile, st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile);
            min_foe_d = std::min(min_foe_d, d);
            if (d <= enemy_threat_reach(eu)) ++lanes;
        }
        int rsc = (src_enemy_lanes - lanes) * 32 + (lanes == 0 ? 45 : 0) + std::min(min_foe_d, 5) * 10;
        if (preserving_force(ctx)) rsc += mission_progress(ctx, su, src_idx, cl.local_idx);
        if (lt.owner_side == 1 || lt.owner_side == 3) {
            rsc += static_cast<int>(lt.supply_value) * 2;
        }
        if (has_blocked_ally_behind && (src_choke >= 6 || src_enemy_lanes > 0)) {
            rsc += 22; // Stepping off chokepoint to let fresh ally step in!
        }
        if (su.category == ArmyCategory::artillery) {
            // Artillery prefers stepping behind an adjacent friendly melee screen!
            for (int nb : lt.nbr) {
                if (nb >= 0 && st.tiles[static_cast<std::size_t>(nb)].occupant_side == 1 &&
                    st.tiles[static_cast<std::size_t>(nb)].occupant_slot != u_slot) {
                    const auto cat = st.friendlies[static_cast<std::size_t>(
                        st.tiles[static_cast<std::size_t>(nb)].occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) {
                        rsc += 24;
                        break;
                    }
                }
            }
        }
        if (rsc > best_retreat_score) {
            best_retreat_score = rsc;
            best_retreat_move = OepAction{
                OepActionKind::move_only, cl.local_idx, -1, -1, -1, false,
                true, false, false, false, false,
                static_cast<std::int16_t>(std::clamp(rsc, -30000, 30000))
            };
        }
    }

    std::sort(obj_move_cands.begin(), obj_move_cands.end(), [](const OepAction& a, const OepAction& b) {
        if (a.prior_score != b.prior_score) return a.prior_score > b.prior_score;
        return a.landing_idx < b.landing_idx;
    });

    // Retain an executable order endpoint even when the rich attack portfolio fills its cap.
    if (ctx.mission_weight > 0 && !obj_move_cands.empty() && obj_move_cands.front().landing_idx == ctx.objective_idx) {
        add_action(obj_move_cands.front());
    }
    if (preserving_force(ctx) && vulnerable_corps(su) && best_retreat_move) add_action(*best_retreat_move);
    if (is_pivotal) {
        // Paper #6 Pivotal 12-action rich portfolio:
        // - Up to 3 attack_only
        for (int i = 0; i < std::min<int>(3, static_cast<int>(attack_only_cands.size())); ++i) {
            add_action(attack_only_cands[static_cast<std::size_t>(i)]);
        }
        // - Up to 5 diverse move_attack:
        //   (1) best raw exchange, (2) best pincer, (3) best standoff/screen,
        //   (4) best swap/fortified choke, (5) best secondary WTA target, then fill up to 5.
        int ma_added = 0;
        if (!move_attack_cands.empty()) {
            const int primary_target = move_attack_cands[0].target_enemy_slot;
            if (add_action(move_attack_cands[0])) ++ma_added;

            auto pick_first = [&](auto pred) {
                if (ma_added >= 5) return;
                for (const auto& c : move_attack_cands) {
                    if (pred(c)) {
                        if (add_action(c)) ++ma_added;
                        break;
                    }
                }
            };
            pick_first([](const OepAction& c) { return c.creates_pincer; });
            pick_first([](const OepAction& c) { return c.is_standoff_screen; });
            pick_first([&](const OepAction& c) {
                return c.requires_vacant_landing || st.tiles[static_cast<std::size_t>(c.landing_idx)].installation >= 0 ||
                       st.tiles[static_cast<std::size_t>(c.landing_idx)].choke_val >= 8;
            });
            pick_first([&](const OepAction& c) { return c.target_enemy_slot != primary_target; });
            for (const auto& c : move_attack_cands) {
                if (ma_added >= 5) break;
                if (add_action(c)) ++ma_added;
            }
        }
        // - Up to 2 move_only objective captures / clear->occupy / swap-unblock.
        for (int i = 0; i < std::min<int>(2, static_cast<int>(obj_move_cands.size())); ++i) {
            add_action(obj_move_cands[static_cast<std::size_t>(i)]);
        }
        // - 1 tactical screen / pincer / advance / amphibious stage.
        if (best_tactical_move) add_action(*best_tactical_move);
        // - 1 retreat / shelter / step-aside.
        if (best_retreat_move) add_action(*best_retreat_move);
        // - If still under cap (12) and no enemies (e.g. A3N disabled on rear unit), fill with diverse vacant moves.
        if (act_cnt < max_actions && !cand_landings.empty()) {
            for (const auto& cl : cand_landings) {
                if (act_cnt >= max_actions) break;
                if (cl.requires_vacant) continue;
                add_action({OepActionKind::move_only, cl.local_idx, -1, -1, -1, false, false, false, false, false, false, 0});
            }
        }
    } else {
        // Paper #6 Active 4-action compact helper portfolio:
        // [0] wait, [1] best attack/move_attack, [2] best objective/tactical move, [3] retreat (or 2nd best attack).
        std::optional<OepAction> best_atk;
        if (!attack_only_cands.empty()) best_atk = attack_only_cands[0];
        if (!move_attack_cands.empty() &&
            (!best_atk || move_attack_cands[0].prior_score > best_atk->prior_score)) {
            best_atk = move_attack_cands[0];
        }
        if (best_atk) add_action(*best_atk);

        if (!obj_move_cands.empty()) add_action(obj_move_cands[0]);
        else if (best_tactical_move) add_action(*best_tactical_move);

        const bool wounded = static_cast<int>(su.strength) * 100 <= static_cast<int>(su.max_strength) * 45;
        if ((wounded || has_blocked_ally_behind) && best_retreat_move) {
            add_action(*best_retreat_move);
        } else if (best_tactical_move) {
            add_action(*best_tactical_move);
        } else if (best_retreat_move) {
            add_action(*best_retreat_move);
        }
    }

    // 5. Build Cavalry Blitz follow-up table (up to 4 options: [0] none, [1..2] occupy vacated/adjacent city, [3] 2nd attack).
    auto& b_arr = ctx.blitz_options[static_cast<std::size_t>(u_slot)];
    int& b_cnt = ctx.blitz_counts[static_cast<std::size_t>(u_slot)];
    b_cnt = 0;
    b_arr[static_cast<std::size_t>(b_cnt++)] = {OepActionKind::wait, -1, -1};
    if (su.category == ArmyCategory::cavalry && can_attack) {
        // Prefer stepping into adjacent enemy-held city/objective (vacated by stationary blitz kill!).
        for (const auto& cl : cand_landings) {
            if (b_cnt >= kMaxBlitzOptions - 1) break;
            const auto& lt = st.tiles[static_cast<std::size_t>(cl.local_idx)];
            if (lt.city_value > 0 && lt.owner_side == 2 &&
                ctx.grid.distance(src_world, cl.world_tile) <= 2) {
                b_arr[static_cast<std::size_t>(b_cnt++)] = {OepActionKind::move_only, cl.local_idx, -1};
            }
        }
        // Also allow a second attack on another adjacent visible enemy!
        for (const auto& ac : attack_only_cands) {
            if (b_cnt >= kMaxBlitzOptions) break;
            b_arr[static_cast<std::size_t>(b_cnt++)] = {OepActionKind::attack_only, ac.target_idx, ac.target_enemy_slot};
        }
    }
}

void apply_commander_style(ClusterContext& ctx, const CommanderSnapshot& commander) {
    const auto traits = resolve_commander_traits(*ctx.defs, commander);
    const float risk = std::clamp<int>(traits.risk_appetite, -2, 2) * 0.18f;
    const float caution = std::clamp<int>(traits.retreat_threshold, -2, 2) * 0.10f;
    const float concentration = std::clamp<int>(traits.concentration_bias, -2, 2) * 0.12f;
    const float experience = commander_experience_stability(commander) / 100.0f;
    const int cavalry = std::clamp(commander.abilities[1], 0, 8);
    const int artillery = std::clamp(commander.abilities[2], 0, 8);
    ctx.w_off *= 1.0f + risk - caution;
    ctx.w_def *= 1.0f - risk + caution + experience;
    ctx.w_siege *= 1.0f + concentration + (artillery - cavalry) * 0.055f;
    ctx.w_flank *= 1.0f + risk * 0.5f + (cavalry - artillery) * 0.055f;
}

bool build_cluster_context(const CombatSnapshot& position,
                           const CombatDefinitions& definitions,
                           int country,
                           AiSearchBounds bounds,
                           const FrontOrder* order,
                           std::span<const std::uint8_t> vis,
                           const BoardTacticalScan& scan,
                           const std::vector<UnitTierClassification>& tiers,
                           int anchor_tile,
                           bool asymmetric_disabled,
                           const OepClusterConfig& config,
                           ClusterContext& ctx) {
    ctx.board = &position;
    ctx.defs = &definitions;
    ctx.grid = position.grid;
    ctx.country = country;
    ctx.directive_target = order && order->target >= 0 && order->target < position.grid.tile_count() ? order->target : -1;
    ctx.directive_mission = order ? order->mission : FrontMission::advance;
    ctx.dynamic_battlefield = position.dynamic_battlefield;
    ctx.city_industry = position.city_industry;
    const auto it_mv = definitions.terrain_movement.find(0);
    ctx.inf_move_cost = (it_mv != definitions.terrain_movement.end() && it_mv->second > 0) ? it_mv->second : 2;
    ctx.doctrine = resolve_doctrine_profile(definitions, position.countries.at(country), country);
    ctx.w_off = static_cast<float>(ctx.doctrine.offense_tempo) / 100.0f;
    ctx.w_def = static_cast<float>(ctx.doctrine.depth_defense) / 100.0f;
    ctx.w_siege = static_cast<float>(ctx.doctrine.siege_concentration) / 100.0f;
    ctx.w_flank = static_cast<float>(ctx.doctrine.flank_maneuver) / 100.0f;
    ctx.w_amph = static_cast<float>(ctx.doctrine.amphibious_projection) / 100.0f;
    const TheaterDirective* directive = nullptr;
    if (position.city_industry && ctx.directive_target >= 0) {
        const auto& directives = position.countries.at(country).theater_directives;
        const auto it = directives.find(order->sector);
        if (it != directives.end() && it->second.target == order->target && it->second.mission == order->mission) {
            directive = &it->second;
        }
        ctx.mission_weight = 1.0f;
        const auto& target = position.tiles[static_cast<std::size_t>(order->target)];
        const bool known_owner = target.terrain_id != 1 || target.construction ||
                                 is_tile_directly_visible(position, vis, order->target);
        const bool friendly = known_owner && target.country && countries_allied(position, country, *target.country);
        if (order->mission == FrontMission::advance && friendly) ctx.mission_weight = 0.0f;
        if (order->mission == FrontMission::regroup) {
            if (friendly) ctx.rally_tile = order->target;
            else {
                for (const auto& site : scan.own_sites) {
                    if (!site.threatened && (ctx.rally_tile < 0 || ctx.grid.distance(anchor_tile, site.tile) <
                                                                 ctx.grid.distance(anchor_tile, ctx.rally_tile))) {
                        ctx.rally_tile = site.tile;
                    }
                }
            }
        }
        if (preserving_force(ctx)) {
            ctx.w_def *= order->mission == FrontMission::regroup ? 1.7f : 1.35f;
            if (order->mission == FrontMission::regroup) ctx.w_off *= 0.75f;
        }
    }

    // Precompute flat defense lookup tables.
    for (const auto& [tt, dp] : definitions.terrain_penalties) {
        if (tt >= 0 && tt < 16) ctx.terrain_pen_table[static_cast<std::size_t>(tt)] = dp;
    }
    for (const auto& [inst, dp] : definitions.installation_penalties) {
        if (inst >= 0 && inst < 8) ctx.inst_pen_table[static_cast<std::size_t>(inst)] = dp;
    }
    for (const auto& [ct, vec] : definitions.construction_avoid) {
        if (ct >= 0 && ct < 8) {
            for (std::size_t lv = 0; lv < std::min<std::size_t>(vec.size(), 8); ++lv) {
                ctx.construction_avoid_table[static_cast<std::size_t>(ct)][lv] = static_cast<std::int16_t>(vec[lv]);
            }
        }
    }

    // Resolve territory rank for baseline pop[0] ordering without allocating a formation_tiles vector.
    const auto& terr_order = position.countries.at(country).territory_order;
    auto territory_rank_of = [&](int w_tile) -> int {
        const auto it = std::find(terr_order.begin(), terr_order.end(), w_tile);
        if (it != terr_order.end()) return static_cast<int>(it - terr_order.begin());
        return static_cast<int>(terr_order.size()) + w_tile;
    };

    // 1. Select coupled friendly cluster units (up to max_cluster_units <= 8), anchor first.
    const int anchor_cls_idx = [&]() {
        for (int i = 0; i < static_cast<int>(tiers.size()); ++i) {
            if (tiers[static_cast<std::size_t>(i)].tile == anchor_tile) return i;
        }
        return -1;
    }();
    if (anchor_cls_idx < 0) return false;

    std::vector<int> selected_cls{anchor_cls_idx};
    const int max_f = std::clamp(config.max_cluster_units, 1, kMaxClusterFriendly);

    // Iteratively pull in coupled Pivotal/Active units (or nearby units when A3N is disabled).
    std::vector<int> candidate_indices;
    for (int i = 0; i < static_cast<int>(tiers.size()); ++i) {
        if (i == anchor_cls_idx) continue;
        const auto& c = tiers[static_cast<std::size_t>(i)];
        if (!asymmetric_disabled && c.tier == UnitAbstractionTier::routine) continue;
        candidate_indices.push_back(i);
    }
    std::sort(candidate_indices.begin(), candidate_indices.end(), [&](int a, int b) {
        const auto& ca = tiers[static_cast<std::size_t>(a)];
        const auto& cb = tiers[static_cast<std::size_t>(b)];
        if (ca.amphibious_coupled != cb.amphibious_coupled) return ca.amphibious_coupled > cb.amphibious_coupled;
        if (ca.tier != cb.tier) return ca.tier > cb.tier;
        if (ca.criticality != cb.criticality) return ca.criticality > cb.criticality;
        const int da = position.grid.distance(anchor_tile, ca.tile);
        const int db = position.grid.distance(anchor_tile, cb.tile);
        if (da != db) return da < db;
        return ca.tile < cb.tile;
    });

    int pivotal_in_cluster = (tiers[static_cast<std::size_t>(anchor_cls_idx)].tier == UnitAbstractionTier::pivotal) ? 1 : 0;
    bool progress = true;
    while (progress && static_cast<int>(selected_cls.size()) < max_f) {
        progress = false;
        for (int ci : candidate_indices) {
            if (static_cast<int>(selected_cls.size()) >= max_f) break;
            if (std::find(selected_cls.begin(), selected_cls.end(), ci) != selected_cls.end()) continue;
            const auto& cand = tiers[static_cast<std::size_t>(ci)];
            if (!asymmetric_disabled && cand.tier == UnitAbstractionTier::pivotal &&
                pivotal_in_cluster >= config.max_pivotal_per_cluster) {
                continue;
            }
            bool coupled = false;
            for (int si : selected_cls) {
                const auto& existing = tiers[static_cast<std::size_t>(si)];
                const int d = position.grid.distance(cand.tile, existing.tile);
                if (d <= 4) {
                    coupled = true;
                    break;
                }
                if (cand.amphibious_coupled && existing.amphibious_coupled && d <= 6) {
                    coupled = true;
                    break;
                }
                // Shared visible enemy within firing/assault reach of both units.
                if (d <= 6) {
                    for (const auto& foe : scan.visible_enemies) {
                        if (position.grid.distance(cand.tile, foe.tile) <= 4 &&
                            position.grid.distance(existing.tile, foe.tile) <= 4) {
                            coupled = true;
                            break;
                        }
                    }
                    if (coupled) break;
                }
            }
            if (coupled) {
                if (position.city_industry) {
                    const auto& peer = *position.tiles[static_cast<std::size_t>(cand.tile)].unit;
                    const auto peer_order = directive_front_order(position, definitions, country, peer);
                    if (peer_order && (!order || peer_order->mission != order->mission ||
                        peer_order->target != order->target || peer_order->sector != order->sector)) continue;
                }
                selected_cls.push_back(ci);
                if (cand.tier == UnitAbstractionTier::pivotal) ++pivotal_in_cluster;
                progress = true;
            }
        }
    }

    // 2. Select known directly-visible hostile enemies near the cluster (<= 12).
    const int max_e = std::clamp(config.max_cluster_enemies, 1, kMaxClusterEnemy);
    std::vector<std::pair<int, int>> enemy_ranked; // (priority, scan_index)
    for (int ei = 0; ei < static_cast<int>(scan.visible_enemies.size()); ++ei) {
        const auto& foe = scan.visible_enemies[static_cast<std::size_t>(ei)];
        int min_d = 99;
        for (int si : selected_cls) {
            min_d = std::min(min_d, position.grid.distance(tiers[static_cast<std::size_t>(si)].tile, foe.tile));
        }
        if (min_d <= 5) {
            int prio = (6 - min_d) * 30 + (foe.on_site ? 45 : 0) + (foe.is_objective ? 40 : 0) +
                       (foe.has_commander ? 20 : 0);
            if (ctx.mission_weight > 0 && foe.tile == ctx.directive_target) prio += 120;
            enemy_ranked.emplace_back(prio, ei);
        }
    }
    std::sort(enemy_ranked.begin(), enemy_ranked.end(), [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return scan.visible_enemies[static_cast<std::size_t>(a.second)].tile <
               scan.visible_enemies[static_cast<std::size_t>(b.second)].tile;
    });
    if (static_cast<int>(enemy_ranked.size()) > max_e) {
        enemy_ranked.resize(static_cast<std::size_t>(max_e));
    }

    // Check if there is any nearby hostile city/objective within reach even if enemies list is empty.
    bool has_near_hostile_site = false;
    for (const auto& hs : scan.hostile_sites) {
        for (int si : selected_cls) {
            if (position.grid.distance(tiers[static_cast<std::size_t>(si)].tile, hs.tile) <= 4) {
                has_near_hostile_site = true;
                break;
            }
        }
        if (has_near_hostile_site) break;
    }

    // When A3N is enabled and there are NO visible enemies AND NO nearby hostile cities/objectives,
    // no local multi-unit combat optimization is needed (return false -> fast fallback to strategic march).
    const bool near_cut = ctx.mission_weight > 0 && ctx.directive_mission == FrontMission::restore_supply &&
                          position.grid.distance(anchor_tile, ctx.directive_target) <= 4;
    if (!asymmetric_disabled && enemy_ranked.empty() && !has_near_hostile_site && !near_cut) {
        return false;
    }

    // 3. Collect active cluster tiles (<= 96) with strict priority:
    //    (a) friendly & enemy unit tiles, (b) hostile cities near cluster,
    //    (c) reachable tiles of friendly units, (d) approach corridors between enemies & friendlies (for Ply-2!),
    //    (e) immediate 6 neighbors of units & landings.
    auto& st = ctx.initial_state;
    st = LocalClusterState{};

    const int goal = ctx.mission_weight > 0 && ctx.directive_mission == FrontMission::regroup
        ? ctx.rally_tile : ctx.directive_target;
    auto add_sim_tile = [&](int world_tile) -> std::int8_t {
        if (!tile_in_bounds(position.grid, bounds, world_tile)) return -1;
        const auto& cell = position.tiles[static_cast<std::size_t>(world_tile)];
        if (!cell.active) return -1;
        if (const std::int8_t existing = ctx.tile_map.find(world_tile); existing >= 0) return existing;
        if (st.tile_count >= kMaxClusterTiles) return -1;

        const std::int8_t idx = static_cast<std::int8_t>(st.tile_count++);
        ctx.tile_map.insert(world_tile, idx);
        auto& t = st.tiles[static_cast<std::size_t>(idx)];
        t.world_tile = world_tile;
        ctx.order_distance[static_cast<std::size_t>(idx)] = goal >= 0 ? position.grid.distance(world_tile, goal) : -1;
        t.terrain_id = static_cast<std::int8_t>(std::clamp(cell.terrain_id, 0, 127));
        t.vegetation = static_cast<std::int8_t>(std::clamp(cell.vegetation, 0, 127));
        if (const auto tit = definitions.terrain_type_by_id.find(cell.terrain_id);
            tit != definitions.terrain_type_by_id.end()) {
            t.terrain_type = static_cast<std::int8_t>(std::clamp(tit->second, 0, 15));
        }
        const bool directly_vis = is_tile_directly_visible(position, vis, world_tile);
        // Strictly fog-safe: never read `cell.country` on an unobserved open-sea tile without a port (hidden ship marker).
        if ((directly_vis || cell.terrain_id != 1 || cell.construction) && cell.country) {
            if (*cell.country == country) t.owner_side = 1;
            else if (countries_hostile(position, country, *cell.country)) t.owner_side = 2;
            else if (countries_allied(position, country, *cell.country)) t.owner_side = 3;
        }
        if (cell.construction) {
            t.construction_type = static_cast<std::int8_t>(std::clamp(cell.construction->type, -1, 7));
            t.construction_level = static_cast<std::int8_t>(std::clamp(cell.construction->level, 0, 8));
            // Strictly fog-safe: unseen enemy construction durability defaults to 100!
            const int dur = (directly_vis || t.owner_side == 1 || t.owner_side == 3)
                ? cell.construction->durability : 100;
            t.construction_durability = static_cast<std::int8_t>(std::clamp(dur, 0, 100));
            t.is_capital = (cell.construction->capital_id >= 0);
        }
        // Strictly fog-safe: only read installation & fire on directly visible or friendly/allied tiles!
        if (directly_vis || t.owner_side == 1 || t.owner_side == 3) {
            if (cell.installation) {
                t.installation = static_cast<std::int8_t>(std::clamp(*cell.installation, -1, 7));
                t.installation_durability = static_cast<std::int8_t>(std::clamp(cell.installation_durability, 0, 100));
            }
            t.fire = static_cast<std::int8_t>(std::clamp(cell.fire, 0, 10));
        }
        t.objective = static_cast<std::int8_t>(std::clamp(cell.objective, 0, 2));
        t.city_value = static_cast<std::int16_t>(std::clamp(site_strategic_value(cell), 0, 1000));
        t.is_coastal = (t.city_value > 0) && (cell.terrain_id == 1 || has_adjacent_sea(position, world_tile));
        t.supply_value = cell.construction
            ? static_cast<std::int16_t>(std::clamp(construction_supply(cell, definitions), 0, 300))
            : std::int16_t{0};
        t.choke_val = (ctx.dynamic_battlefield && cell.terrain_id != 1)
            ? static_cast<std::int16_t>(chokepoint_value(position, definitions, world_tile))
            : std::int16_t{0};
        t.move_cost = static_cast<std::int8_t>(std::clamp(cell.movement_cost, 1, 16));
        t.river_edges = cell.river_edges;
        t.bridge_edges = static_cast<std::uint8_t>(cell.bridge_edges[0] | cell.bridge_edges[1] | cell.bridge_edges[2]);
        t.sea_blocked_edges = cell.sea_blocked_edges;
        for (const auto& own_s : scan.own_sites) {
            if (own_s.tile == world_tile && own_s.threatened) {
                t.initially_threatened_own_site = true;
                break;
            }
        }
        return idx;
    };

    // Priority (a): friendly cluster units & enemy cluster units.
    for (int ci : selected_cls) {
        (void)add_sim_tile(tiers[static_cast<std::size_t>(ci)].tile);
    }
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        (void)add_sim_tile(scan.visible_enemies[static_cast<std::size_t>(ei)].tile);
    }
    // Priority (b): nearby hostile cities/ports/objectives & threatened own cities.
    if (ctx.mission_weight > 0 && position.grid.distance(anchor_tile, ctx.directive_target) <= 6) {
        ctx.objective_idx = add_sim_tile(ctx.directive_target);
    }
    for (const auto& hs : scan.hostile_sites) {
        if (position.grid.distance(anchor_tile, hs.tile) <= 5) (void)add_sim_tile(hs.tile);
    }
    for (const auto& os : scan.own_sites) {
        if (os.threatened && position.grid.distance(anchor_tile, os.tile) <= 4) (void)add_sim_tile(os.tile);
    }
    // Priority (c): 6 neighbors of all friendly & enemy cluster units.
    for (int ci : selected_cls) {
        for (int nb : position.grid.neighbors(tiers[static_cast<std::size_t>(ci)].tile)) {
            if (nb >= 0) (void)add_sim_tile(nb);
        }
    }
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        for (int nb : position.grid.neighbors(scan.visible_enemies[static_cast<std::size_t>(ei)].tile)) {
            if (nb >= 0) (void)add_sim_tile(nb);
        }
    }
    // Priority (d): Approach corridors between enemies and friendlies within threat reach (crucial for Ply-2 cavalry!).
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        const auto& foe = scan.visible_enemies[static_cast<std::size_t>(ei)];
        const int ew = foe.tile;
        const int max_d = (foe.category == ArmyCategory::cavalry || foe.move_radius >= 3) ? 4 : 3;
        for (int ci : selected_cls) {
            if (st.tile_count >= kMaxClusterTiles - 12) break;
            const int fw = tiers[static_cast<std::size_t>(ci)].tile;
            const int d_ef = position.grid.distance(ew, fw);
            if (d_ef < 2 || d_ef > max_d) continue;
            for (int n1 : position.grid.neighbors(ew)) {
                if (n1 < 0) continue;
                if (position.grid.distance(n1, fw) < d_ef) {
                    (void)add_sim_tile(n1);
                    if (d_ef >= 3) {
                        for (int n2 : position.grid.neighbors(n1)) {
                            if (n2 >= 0 && position.grid.distance(n2, fw) < d_ef &&
                                position.grid.distance(n2, ew) <= 2) {
                                (void)add_sim_tile(n2);
                            }
                        }
                    }
                }
            }
        }
    }
    // Priority (e): Friendly unit movement destinations (cached & reused directly in build_unit_portfolio!).
    std::array<MovementSearch, kMaxClusterFriendly> reach_cache{};
    std::array<bool, kMaxClusterFriendly> has_reach_cache{};
    for (int si = 0; si < static_cast<int>(selected_cls.size()) && si < kMaxClusterFriendly; ++si) {
        const auto& cls = tiers[static_cast<std::size_t>(selected_cls[static_cast<std::size_t>(si)])];
        if (!cls.can_move) continue;
        reach_cache[static_cast<std::size_t>(si)] = query_movement(position, definitions, cls.tile,
            {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
        has_reach_cache[static_cast<std::size_t>(si)] = true;
        for (int dst : reach_cache[static_cast<std::size_t>(si)].destinations) {
            (void)add_sim_tile(dst);
            if (st.tile_count >= kMaxClusterTiles - 6) break;
        }
    }
    // Priority (f): Neighbors of already-added landing tiles (for envelopment/surrounding checks).
    const int base_count = st.tile_count;
    for (int i = 0; i < base_count && st.tile_count < kMaxClusterTiles; ++i) {
        for (int nb : position.grid.neighbors(st.tiles[static_cast<std::size_t>(i)].world_tile)) {
            if (nb >= 0 && st.tile_count < kMaxClusterTiles) (void)add_sim_tile(nb);
        }
    }

    // Populate friendly units into LocalClusterState.
    st.friendly_count = 0;
    for (int ci : selected_cls) {
        const auto& cls = tiers[static_cast<std::size_t>(ci)];
        const std::int8_t li = ctx.tile_map.find(cls.tile);
        if (li < 0) continue;
        const int slot = st.friendly_count++;
        const auto& u = *position.tiles[static_cast<std::size_t>(cls.tile)].unit;
        if (directive && ctx.mission_weight > 0 && u.identity != 0 &&
            std::find(directive->assigned_reserves.begin(), directive->assigned_reserves.end(), u.identity) !=
                directive->assigned_reserves.end()) {
            ctx.mission_weight = std::min(1.8f, ctx.mission_weight + 0.4f);
        }
        st.friendlies[static_cast<std::size_t>(slot)] =
            make_sim_unit(position, definitions, cls.tile, li, u, country, true, cls.is_garrison_reserved);
        const auto category = st.friendlies[static_cast<std::size_t>(slot)].category;
        if (category != ArmyCategory::navy && category != ArmyCategory::fort && cls.can_move) ctx.has_assault_corps = true;
        st.tiles[static_cast<std::size_t>(li)].occupant_side = 1;
        st.tiles[static_cast<std::size_t>(li)].occupant_slot = static_cast<std::int8_t>(slot);
        ctx.friendly_world_tiles[static_cast<std::size_t>(slot)] = cls.tile;
        ctx.friendly_territory_rank[static_cast<std::size_t>(slot)] = territory_rank_of(cls.tile);
        ctx.friendly_tiers[static_cast<std::size_t>(slot)] =
            asymmetric_disabled ? UnitAbstractionTier::pivotal : cls.tier;
        ctx.friendly_can_move[static_cast<std::size_t>(slot)] = cls.can_move;
        ctx.friendly_can_attack[static_cast<std::size_t>(slot)] = cls.can_attack;
        ctx.friendly_can_wait[static_cast<std::size_t>(slot)] =
            (u.behavior == 0 || u.behavior == 2 || u.behavior == 3);
        ctx.friendly_amphibious[static_cast<std::size_t>(slot)] = cls.amphibious_coupled;
    }
    if (st.friendly_count == 0) return false;

    // Populate known visible enemy units into LocalClusterState.
    st.enemy_count = 0;
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        const int ew = scan.visible_enemies[static_cast<std::size_t>(ei)].tile;
        const std::int8_t li = ctx.tile_map.find(ew);
        if (li < 0) continue;
        const auto& cell = position.tiles[static_cast<std::size_t>(ew)];
        if (!cell.unit || !cell.force_country()) continue;
        const int slot = st.enemy_count++;
        st.enemies[static_cast<std::size_t>(slot)] =
            make_sim_unit(position, definitions, ew, li, *cell.unit, *cell.force_country(), false, false);
        st.tiles[static_cast<std::size_t>(li)].occupant_side = 2;
        st.tiles[static_cast<std::size_t>(li)].occupant_slot = static_cast<std::int8_t>(slot);
    }

    // Populate static ally anchors inside cluster tiles (spent own units, uncommanded player_sector units, allied units).
    st.static_ally_count = 0;
    st.spent_friendly_count = 0;
    for (int i = 0; i < st.tile_count; ++i) {
        auto& t = st.tiles[static_cast<std::size_t>(i)];
        if (t.occupant_side != 0) continue;
        if (!is_tile_directly_visible(position, vis, t.world_tile)) continue;
        const auto& cell = position.tiles[static_cast<std::size_t>(t.world_tile)];
        if (!cell.unit || !cell.force_country()) continue;
        const int fc = *cell.force_country();
        if (fc == country || countries_allied(position, country, fc)) {
            const auto& u = *cell.unit;
            if (st.static_ally_count < kMaxClusterStaticAllies) {
                const int slot = st.static_ally_count++;
                st.static_allies[static_cast<std::size_t>(slot)] = {
                    static_cast<std::int8_t>(i),
                    definitions.armies.at(u.definition_index).category,
                    static_cast<std::int16_t>(equipment_bonus_safe(definitions, u, 14, std::nullopt)),
                    static_cast<std::int16_t>(equipment_bonus_safe(definitions, u, 15, std::nullopt))
                };
                t.occupant_side = 3;
                t.occupant_slot = static_cast<std::int8_t>(slot);
            }
            // Own already-spent commanded units near the cluster refresh on Turn 2 (Ply-3 continuation)!
            if (fc == country && commands_unit(position, country, t.world_tile) &&
                st.spent_friendly_count < kMaxClusterSpentFriendly && u.strength > 0) {
                st.spent_friendlies[static_cast<std::size_t>(st.spent_friendly_count++)] =
                    make_sim_unit(position, definitions, t.world_tile, static_cast<std::int8_t>(i), u, country, true, false);
            }
        }
    }

    // Wire local neighbor indices and strictly fog-safe external boundary masks.
    for (int i = 0; i < st.tile_count; ++i) {
        auto& t = st.tiles[static_cast<std::size_t>(i)];
        const auto world_nbrs = position.grid.neighbors(t.world_tile);
        for (int d = 0; d < 6; ++d) {
            const int nw = world_nbrs[static_cast<std::size_t>(d)];
            if (nw < 0) continue;
            const auto& ncell = position.tiles[static_cast<std::size_t>(nw)];
            if (!ncell.active) continue;
            t.active_nbr_mask |= static_cast<std::uint8_t>(1u << d);
            const std::int8_t li = ctx.tile_map.find(nw);
            t.nbr[static_cast<std::size_t>(d)] = li;
            if (li < 0) {
                // External tile outside 96-tile local overlay: strictly fog-safe reads only!
                const bool vis_nb = is_tile_directly_visible(position, vis, nw);
                if (vis_nb && ncell.unit && ncell.force_country()) {
                    const int fc = *ncell.force_country();
                    if (fc == country || countries_allied(position, country, fc)) {
                        t.ext_friendly_unit_mask |= static_cast<std::uint8_t>(1u << d);
                        t.ext_friendly_aura_atk += static_cast<std::int16_t>(
                            equipment_bonus_safe(definitions, *ncell.unit, 14, std::nullopt));
                        t.ext_friendly_aura_def += static_cast<std::int16_t>(
                            equipment_bonus_safe(definitions, *ncell.unit, 15, std::nullopt));
                    } else if (countries_hostile(position, country, fc)) {
                        t.ext_hostile_unit_mask |= static_cast<std::uint8_t>(1u << d);
                        t.ext_hostile_aura_atk += static_cast<std::int16_t>(
                            equipment_bonus_safe(definitions, *ncell.unit, 14, std::nullopt));
                        t.ext_hostile_aura_def += static_cast<std::int16_t>(
                            equipment_bonus_safe(definitions, *ncell.unit, 15, std::nullopt));
                    }
                }
                if ((vis_nb || ncell.terrain_id != 1 || ncell.construction) && ncell.country &&
                    (vis_nb || *ncell.country == country ||
                     countries_allied(position, country, *ncell.country))) {
                    if (is_trench_or_bunker(ncell.installation) &&
                        (!position.dynamic_battlefield || ncell.installation_durability >= 30)) {
                        if (*ncell.country == country || countries_allied(position, country, *ncell.country)) {
                            t.ext_friendly_trench_mask |= static_cast<std::uint8_t>(1u << d);
                        } else if (countries_hostile(position, country, *ncell.country)) {
                            t.ext_hostile_trench_mask |= static_cast<std::uint8_t>(1u << d);
                        }
                    }
                }
            }
        }
    }

    // Collect nearby unseen epistemic danger threats (strictly for danger aversion).
    ctx.epistemic_threat_count = 0;
    for (const auto& ep : scan.epistemic_threats) {
        if (ctx.epistemic_threat_count >= kMaxEpistemicThreats) break;
        if (position.grid.distance(anchor_tile, ep.tile) <= 5) {
            ctx.epistemic_threats[static_cast<std::size_t>(ctx.epistemic_threat_count++)] = ep;
        }
    }

    // Build A3N action portfolios for every friendly unit in the cluster (reusing cached MovementSearch).
    if (ctx.mission_weight > 0) {
        const auto& anchor = *position.tiles[static_cast<std::size_t>(anchor_tile)].unit;
        const CommanderSnapshot* officer = anchor.commander ? &*anchor.commander : nullptr;
        if (directive && directive->lead_commander_id >= 0 &&
            (!officer || officer->definition_id != directive->lead_commander_id)) {
            for (int tile : formation_tiles(position, country)) {
                const auto& cell = position.tiles[static_cast<std::size_t>(tile)];
                if (cell.force_country() == country && cell.unit && cell.unit->commander &&
                    cell.unit->commander->definition_id == directive->lead_commander_id) {
                    officer = &*cell.unit->commander;
                    break;
                }
            }
        }
        if (officer) apply_commander_style(ctx, *officer);
    }
    for (int f = 0; f < st.friendly_count; ++f) {
        const int cap = (ctx.friendly_tiers[static_cast<std::size_t>(f)] == UnitAbstractionTier::pivotal)
            ? std::clamp(config.max_pivotal_actions, 1, kMaxUnitActions)
            : std::clamp(config.max_active_actions, 1, kMaxUnitActions);
        const MovementSearch* cached = has_reach_cache[static_cast<std::size_t>(f)]
            ? &reach_cache[static_cast<std::size_t>(f)]
            : nullptr;
        build_unit_portfolio(ctx, f, position, definitions, country, vis, cap, cached);
    }

    return true;
}

// -----------------------------------------------------------------------------
// Paper #4 Evolutionary Operators: Seeded Doctrines, OX1, Action Crossover,
// 3 Mutation Operators, and Automatic Clear->Occupy & Unblock Tactical Repair
// -----------------------------------------------------------------------------

void repair_genome_choreography(const ClusterContext& ctx, OepGenome& g, SplitMix64& rng) noexcept {
    const int n = ctx.initial_state.friendly_count;
    if (n <= 1) return;

    // Pass 1: If an earlier unit attacks a hostile city/objective target T (or vacates a tile V),
    // promote a later eligible unit's action to occupy T (or step into V).
    // Pass 2: If an earlier unit has requires_vacant_landing on tile X while a later unit
    // attacks/vacates X, swap their positions in g.order!
    for (int i = 0; i < n; ++i) {
        const std::int8_t ui = g.order[static_cast<std::size_t>(i)];
        const auto& act_i = ctx.actions[static_cast<std::size_t>(ui)][static_cast<std::size_t>(g.action_idx[static_cast<std::size_t>(ui)])];

        if (act_i.requires_vacant_landing && act_i.landing_idx >= 0) {
            for (int j = i + 1; j < n; ++j) {
                const std::int8_t uj = g.order[static_cast<std::size_t>(j)];
                const auto& act_j = ctx.actions[static_cast<std::size_t>(uj)][static_cast<std::size_t>(g.action_idx[static_cast<std::size_t>(uj)])];
                const bool j_clears_i =
                    ((act_j.kind == OepActionKind::attack_only || act_j.kind == OepActionKind::move_attack) &&
                     act_j.target_idx == act_i.landing_idx) ||
                    ((act_j.kind == OepActionKind::move_only || act_j.kind == OepActionKind::move_attack) &&
                     ctx.initial_state.friendlies[static_cast<std::size_t>(uj)].start_tile_idx == act_i.landing_idx &&
                     act_j.landing_idx != act_i.landing_idx);
                if (j_clears_i) {
                    std::swap(g.order[static_cast<std::size_t>(i)], g.order[static_cast<std::size_t>(j)]);
                    break;
                }
            }
        }
    }

    // Auto-promote follow-up clear->occupy / swap-unblock when an earlier unit clears a city or vacates a choke.
    for (int i = 0; i < n - 1; ++i) {
        const std::int8_t ui = g.order[static_cast<std::size_t>(i)];
        const auto& act_i = ctx.actions[static_cast<std::size_t>(ui)][static_cast<std::size_t>(g.action_idx[static_cast<std::size_t>(ui)])];
        std::int8_t cleared_tile = -1;
        if ((act_i.kind == OepActionKind::attack_only || act_i.kind == OepActionKind::move_attack) &&
            act_i.target_idx >= 0 &&
            ctx.initial_state.tiles[static_cast<std::size_t>(act_i.target_idx)].city_value > 0) {
            cleared_tile = act_i.target_idx;
        } else if (act_i.kind == OepActionKind::move_only && act_i.is_retreat &&
                   act_i.landing_idx != ctx.initial_state.friendlies[static_cast<std::size_t>(ui)].start_tile_idx) {
            cleared_tile = ctx.initial_state.friendlies[static_cast<std::size_t>(ui)].start_tile_idx;
        }
        if (cleared_tile < 0) continue;

        // Promote at most ONE follow-up unit (scanning from last to first so earlier assault units keep attacking!).
        for (int j = n - 1; j > i; --j) {
            const std::int8_t uj = g.order[static_cast<std::size_t>(j)];
            const int cnt = ctx.action_counts[static_cast<std::size_t>(uj)];
            bool promoted = false;
            for (int a = 1; a < cnt; ++a) {
                const auto& cand = ctx.actions[static_cast<std::size_t>(uj)][static_cast<std::size_t>(a)];
                if (cand.requires_vacant_landing && cand.landing_idx == cleared_tile) {
                    if (rng.chance(60)) {
                        g.action_idx[static_cast<std::size_t>(uj)] = static_cast<std::int8_t>(a);
                    }
                    promoted = true;
                    break;
                }
            }
            if (promoted) break;
        }
    }
}

OepGenome make_baseline_greedy_genome(const ClusterContext& ctx) noexcept {
    OepGenome g{};
    const int n = ctx.initial_state.friendly_count;
    for (int i = 0; i < n; ++i) g.order[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i);
    // Exact territory_order permutation!
    std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
        return ctx.friendly_territory_rank[static_cast<std::size_t>(a)] <
               ctx.friendly_territory_rank[static_cast<std::size_t>(b)];
    });
    for (int u = 0; u < n; ++u) {
        int best_a = 0;
        int best_sc = -1;
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        for (int a = 0; a < cnt; ++a) {
            const auto& act = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
            if (act.requires_vacant_landing) continue; // Myopic single-unit greedy ignores blocked/occupied landings.
            if (act.prior_score > best_sc) {
                best_sc = act.prior_score;
                best_a = a;
            }
        }
        g.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(best_a);
        g.blitz_idx[static_cast<std::size_t>(u)] = 0;
    }
    g.signature = compute_genome_signature(g, n);
    return g;
}

OepGenome make_doctrinal_genome(const ClusterContext& ctx, int doctrine_seed, SplitMix64& rng) noexcept {
    OepGenome g{};
    const int n = ctx.initial_state.friendly_count;
    for (int i = 0; i < n; ++i) g.order[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i);

    auto has_pincer_action = [&](int u) {
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        for (int a = 1; a < cnt; ++a) {
            if (ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)].creates_pincer) return true;
        }
        return false;
    };
    auto has_clear_occupy = [&](int u) {
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        for (int a = 1; a < cnt; ++a) {
            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
            if (ac.requires_vacant_landing && ac.is_objective_capture) return true;
        }
        return false;
    };

    if (doctrine_seed == 1) {
        // Napoleonic Combined-Arms: Artillery/Navy -> Sappers -> Flanker Infantry -> Assault Infantry -> Cavalry -> Transports.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            auto role = [&](int u) {
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                if (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) return 6;
                if (su.army_type == 5 || su.has_skill_4) return 5;
                if (su.transported) return 1;
                if (su.category == ArmyCategory::infantry) return has_pincer_action(u) ? 4 : 3;
                if (su.category == ArmyCategory::cavalry) return 2;
                return 0;
            };
            const int ra = role(a), rb = role(b);
            if (ra != rb) return ra > rb;
            return a < b;
        });
    } else if (doctrine_seed == 2) {
        // City-Capture / Amphibious Clear-Then-Occupy: Escorts/Ranged Clearers -> High-Dmg Attackers -> Occupiers/Transports.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            auto role = [&](int u) {
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                if (su.category == ArmyCategory::navy || su.category == ArmyCategory::artillery) return 5;
                if (su.transported || has_clear_occupy(u)) return 1;
                return 3;
            };
            const int ra = role(a), rb = role(b);
            if (ra != rb) return ra > rb;
            return a < b;
        });
    } else if (doctrine_seed == 3) {
        // Preservation / Unblock / Counter-Defense: Wounded/Blockers vacate first -> Screen/Trench -> Artillery -> Attackers.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            auto role = [&](int u) {
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                const bool wounded = static_cast<int>(su.strength) * 100 <= static_cast<int>(su.max_strength) * 45;
                if (wounded) return 5;
                if (su.category == ArmyCategory::artillery) return 3;
                return 2;
            };
            const int ra = role(a), rb = role(b);
            if (ra != rb) return ra > rb;
            return a < b;
        });
    } else if (doctrine_seed == 4) {
        // Pincer-First Envelopment: Flankers FIRST -> Artillery -> Assault -> Cavalry.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            const int pa = has_pincer_action(a) ? 1 : 0;
            const int pb = has_pincer_action(b) ? 1 : 0;
            if (pa != pb) return pa > pb;
            return a < b;
        });
    } else if (doctrine_seed == 5) {
        // Blitz / Soften-then-Stationary-Cavalry-Kill.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            const auto ca = ctx.initial_state.friendlies[static_cast<std::size_t>(a)].category;
            const auto cb = ctx.initial_state.friendlies[static_cast<std::size_t>(b)].category;
            const int pa = (ca == ArmyCategory::cavalry) ? 1 : 2;
            const int pb = (cb == ArmyCategory::cavalry) ? 1 : 2;
            if (pa != pb) return pa > pb;
            return a < b;
        });
    }

    // Identify the dedicated occupier slot (last eligible unit in execution order, e.g. transport or final cavalry).
    int dedicated_occupier = -1;
    if (n >= 2 && (doctrine_seed == 1 || doctrine_seed == 2)) {
        for (int pos = n - 1; pos >= 1; --pos) {
            const int u = g.order[static_cast<std::size_t>(pos)];
            if (ctx.initial_state.friendlies[static_cast<std::size_t>(u)].transported || has_clear_occupy(u)) {
                dedicated_occupier = u;
                break;
            }
        }
    }

    for (int u = 0; u < n; ++u) {
        const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        int pick = 0;
        const bool wounded = static_cast<int>(su.strength) * 100 <= static_cast<int>(su.max_strength) * 45;

        if (doctrine_seed == 3 && wounded) {
            for (int a = 1; a < cnt; ++a) {
                if (ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)].is_retreat) {
                    pick = a;
                    break;
                }
            }
        } else if (doctrine_seed == 3) {
            // Look for swap/unblock or screened standoff or hold!
            int best_s = 0;
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                int s = ac.prior_score;
                if (ac.requires_vacant_landing) s += 45;
                if (ac.is_standoff_screen) s += 35;
                if (su.category == ArmyCategory::artillery && ac.is_retreat) s += 40;
                if (s > best_s) { best_s = s; pick = a; }
            }
        } else if ((doctrine_seed == 1 || doctrine_seed == 2) && u == dedicated_occupier) {
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.is_objective_capture && ac.kind == OepActionKind::move_only) {
                    pick = a;
                    break;
                }
            }
        } else if (doctrine_seed == 1 || doctrine_seed == 2) {
            // Clearers / breachers / assault units pick their best attack (avoiding premature blocked move_only!).
            int best_s = std::numeric_limits<int>::min();
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.requires_vacant_landing) continue;
                int s = ac.prior_score;
                if (ac.kind == OepActionKind::attack_only) s += 20;
                else if (ac.kind == OepActionKind::move_attack) s += 10;
                if (s > best_s) { best_s = s; pick = a; }
            }
            if (best_s < -20) pick = 0;
        } else if (doctrine_seed == 4 && has_pincer_action(u)) {
            int best_s = std::numeric_limits<int>::min();
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.creates_pincer && ac.prior_score > best_s) {
                    best_s = ac.prior_score;
                    pick = a;
                }
            }
        } else if (doctrine_seed == 5 && su.category == ArmyCategory::cavalry) {
            // Prefer stationary attack_only to preserve movement for blitz capture!
            int best_s = std::numeric_limits<int>::min();
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.kind == OepActionKind::attack_only && ac.prior_score > best_s) {
                    best_s = ac.prior_score;
                    pick = a;
                }
            }
            if (pick == 0 && cnt > 1) pick = 1;
        } else {
            int best_s = -10;
            for (int a = 0; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.requires_vacant_landing) continue;
                int s = ac.prior_score + (ac.is_objective_capture ? 25 : 0);
                if (s > best_s) { best_s = s; pick = a; }
            }
        }
        g.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(pick);
        const int bcnt = ctx.blitz_counts[static_cast<std::size_t>(u)];
        g.blitz_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(bcnt > 1 ? 1 : 0);
    }
    repair_genome_choreography(ctx, g, rng);
    g.signature = compute_genome_signature(g, n);
    return g;
}

OepGenome crossover_and_mutate(const ClusterContext& ctx, const OepGenome& pa, const OepGenome& pb,
                               SplitMix64& rng) noexcept {
    OepGenome child{};
    const int n = ctx.initial_state.friendly_count;

    // 1. Order Crossover (OX1) on execution permutation.
    if (n <= 1) {
        child.order[0] = 0;
    } else {
        int c1 = rng.next_int(n);
        int c2 = rng.next_int(n);
        if (c1 > c2) std::swap(c1, c2);
        std::array<bool, kMaxClusterFriendly> used{};
        for (int i = c1; i <= c2; ++i) {
            const std::int8_t v = pa.order[static_cast<std::size_t>(i)];
            child.order[static_cast<std::size_t>(i)] = v;
            used[static_cast<std::size_t>(v)] = true;
        }
        int write_pos = (c2 + 1) % n;
        for (int step = 0; step < n; ++step) {
            const std::int8_t v = pb.order[static_cast<std::size_t>((c2 + 1 + step) % n)];
            if (!used[static_cast<std::size_t>(v)]) {
                child.order[static_cast<std::size_t>(write_pos)] = v;
                used[static_cast<std::size_t>(v)] = true;
                write_pos = (write_pos + 1) % n;
            }
        }
    }

    // 2. Step-by-step legal-preserving uniform action crossover.
    for (int u = 0; u < n; ++u) {
        const bool from_a = rng.chance(50);
        child.action_idx[static_cast<std::size_t>(u)] = from_a
            ? pa.action_idx[static_cast<std::size_t>(u)]
            : pb.action_idx[static_cast<std::size_t>(u)];
        child.blitz_idx[static_cast<std::size_t>(u)] = from_a
            ? pa.blitz_idx[static_cast<std::size_t>(u)]
            : pb.blitz_idx[static_cast<std::size_t>(u)];
    }

    // 3a. Mutation Operator 1: Action / Blitz Mutation (p = 0.55).
    if (rng.chance(55)) {
        const int u = rng.next_int(n);
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        if (cnt > 1) {
            child.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(cnt));
        }
        const int bcnt = ctx.blitz_counts[static_cast<std::size_t>(u)];
        if (bcnt > 1 && rng.chance(50)) {
            child.blitz_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(bcnt));
        }
    }

    // 3b. Mutation Operator 2: Sequence Swap Mutation (p = 0.45).
    if (n >= 2 && rng.chance(45)) {
        const int i = rng.next_int(n);
        int j = rng.next_int(n - 1);
        if (j >= i) ++j;
        std::swap(child.order[static_cast<std::size_t>(i)], child.order[static_cast<std::size_t>(j)]);
    }

    // 3c. Mutation Operator 3: WTA Target-Redistribution Mutation (p = 0.30).
    if (n >= 2 && ctx.initial_state.enemy_count >= 2 && rng.chance(30)) {
        std::array<int, kMaxClusterEnemy> target_hits{};
        for (int u = 0; u < n; ++u) {
            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(child.action_idx[static_cast<std::size_t>(u)])];
            if (ac.target_enemy_slot >= 0 && ac.target_enemy_slot < ctx.initial_state.enemy_count) {
                ++target_hits[static_cast<std::size_t>(ac.target_enemy_slot)];
            }
        }
        for (int u = 0; u < n; ++u) {
            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(child.action_idx[static_cast<std::size_t>(u)])];
            if (ac.target_enemy_slot >= 0 && target_hits[static_cast<std::size_t>(ac.target_enemy_slot)] >= 2) {
                const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                for (int a = 1; a < cnt; ++a) {
                    const auto& alt = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                    if ((alt.target_enemy_slot >= 0 && alt.target_enemy_slot != ac.target_enemy_slot) ||
                        alt.is_objective_capture) {
                        child.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(a);
                        break;
                    }
                }
                break;
            }
        }
    }

    // 4. Automatic Clear->Occupy & Unblock Tactical Repair.
    repair_genome_choreography(ctx, child, rng);
    child.signature = compute_genome_signature(child, n);
    return child;
}

std::uint64_t compute_oep_seed(const ClusterContext& ctx, int round) noexcept {
    SplitMix64 h;
    h.mix(static_cast<std::uint64_t>(ctx.country));
    h.mix(static_cast<std::uint64_t>(round));
    h.mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(ctx.directive_target) + 1000));
    h.mix(static_cast<std::uint64_t>(static_cast<int>(ctx.directive_mission)));

    const auto& st = ctx.initial_state;
    // Strictly own cluster units + directly visible enemies + visible cluster tile terrain/durability.
    // NEVER hashes unit.identity, next_unit_identity, or unseen tiles!
    for (int f = 0; f < st.friendly_count; ++f) {
        const auto& u = st.friendlies[static_cast<std::size_t>(f)];
        h.mix(static_cast<std::uint64_t>(ctx.friendly_world_tiles[static_cast<std::size_t>(f)]));
        h.mix((static_cast<std::uint64_t>(u.strength) << 16) |
              (static_cast<std::uint64_t>(u.movement) << 8) |
              static_cast<std::uint64_t>(u.army_type & 0xff));
        h.mix((static_cast<std::uint64_t>(u.morale + 8) << 8) |
              (u.transported ? 1ULL : 0ULL) |
              (u.attack_blocked ? 2ULL : 0ULL));
    }
    for (int e = 0; e < st.enemy_count; ++e) {
        const auto& u = st.enemies[static_cast<std::size_t>(e)];
        h.mix(static_cast<std::uint64_t>(st.tiles[static_cast<std::size_t>(u.tile_idx)].world_tile));
        h.mix((static_cast<std::uint64_t>(u.strength) << 16) |
              static_cast<std::uint64_t>(u.army_type & 0xff));
    }
    return h.state;
}

std::optional<AiPlan> action_to_live_plan(const ClusterContext& ctx,
                                          const CombatSnapshot& position,
                                          const CombatDefinitions& definitions,
                                          int country,
                                          std::span<const std::uint8_t> vis,
                                          int u_slot,
                                          const OepAction& act) {
    const int src_world = ctx.friendly_world_tiles[static_cast<std::size_t>(u_slot)];
    if (!commands_unit(position, country, src_world)) return std::nullopt;

    if (act.kind == OepActionKind::wait) {
        return AiPlan{-1, src_world, src_world, -1, AiPlanKind::move_or_wait};
    }

    const auto is_vacant_reachable = [&](int dst_w) -> bool {
        if (dst_w == src_world || !is_tile_directly_visible(position, vis, dst_w)) return false;
        if (position.tiles[static_cast<std::size_t>(dst_w)].unit) return false;
        const auto& vl = ctx.legal_vacant_world_landings[static_cast<std::size_t>(u_slot)];
        return std::find(vl.begin(), vl.end(), dst_w) != vl.end();
    };

    if (act.kind == OepActionKind::move_only) {
        if (act.landing_idx < 0) return std::nullopt;
        const int dst_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.landing_idx)].world_tile;
        if (!is_vacant_reachable(dst_world)) return std::nullopt;
        return AiPlan{-1, src_world, dst_world, -1, AiPlanKind::move_or_wait};
    }

    if (act.kind == OepActionKind::attack_only) {
        if (act.target_idx < 0) return std::nullopt;
        const int tgt_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.target_idx)].world_tile;
        if (!is_tile_directly_visible(position, vis, tgt_world)) return std::nullopt;
        const auto& tt = position.tiles[static_cast<std::size_t>(tgt_world)];
        if (!tt.unit || !tile_hostile_to(position, country, tt)) return std::nullopt;
        if (!attack_range_allows(position, definitions, src_world, src_world, tgt_world)) return std::nullopt;
        return AiPlan{-1, src_world, tgt_world, -1, AiPlanKind::attack};
    }

    if (act.kind == OepActionKind::move_attack) {
        if (act.landing_idx < 0 || act.target_idx < 0) return std::nullopt;
        const int land_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.landing_idx)].world_tile;
        const int tgt_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.target_idx)].world_tile;
        if (land_world == src_world || !is_vacant_reachable(land_world)) return std::nullopt;
        if (!is_tile_directly_visible(position, vis, tgt_world)) return std::nullopt;
        const auto& tt = position.tiles[static_cast<std::size_t>(tgt_world)];
        if (!tt.unit || !tile_hostile_to(position, country, tt)) return std::nullopt;
        if (!attack_range_allows(position, definitions, src_world, land_world, tgt_world)) return std::nullopt;
        return AiPlan{-1, src_world, land_world, tgt_world, AiPlanKind::move_attack};
    }

    return std::nullopt;
}

std::vector<UnitTierClassification> classify_unit_tiers_with_scan(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    int country,
    AiSearchBounds bounds,
    const FrontOrder* order,
    std::span<const std::uint8_t> vis,
    const BoardTacticalScan& scan) {
    std::vector<UnitTierClassification> out;
    if (!position.countries.contains(country)) return out;

    const auto& nation = position.countries.at(country);
    out.reserve(32);

    struct UnitMeta {
        int tile = -1;
        ArmyCategory cat = ArmyCategory::infantry;
        bool transported = false;
        int move_rad = 0;
        int min_range = 1;
        int max_range = 1;
        bool wounded = false;
        bool on_choke_or_city = false;
    };
    std::vector<UnitMeta> metas;
    metas.reserve(32);

    auto inspect_own_unit = [&](int tid) {
        if (!tile_in_bounds(position.grid, bounds, tid)) return;
        const auto& cell = position.tiles[static_cast<std::size_t>(tid)];
        if (!cell.active || !cell.unit) return;
        if (!commands_unit(position, country, tid)) return;
        const auto& u = *cell.unit;
        const bool can_move = u.movement > 0 && u.morale != -3 &&
                              (u.behavior == 0 || u.behavior == 1 || u.behavior == 2);
        const bool can_attack = u.fort_cooldown <= 0 && !u.attack_blocked && u.morale != -3;
        if (!can_move && !can_attack) return;

        const auto& army = definitions.armies.at(u.definition_index);
        const int move_rad = can_move ? estimate_move_hex_radius(position, definitions, tid, u) : 0;
        const bool wounded = static_cast<int>(u.strength) * 100 <= static_cast<int>(u.maximum_strength) * 40;
        const bool maybe_garrison = cell.construction.has_value() || cell.objective == 1 ||
                                    u.behavior == 3 || u.commander.has_value();
        const bool g_res = maybe_garrison && reserve_ai_garrison(position, definitions, tid, order != nullptr, vis);

        int crit = 0;

        // 1. Direct visible combat contact & threat proximity.
        int min_foe_d = 99;
        for (const auto& foe : scan.visible_enemies) {
            const int d = position.grid.distance(tid, foe.tile);
            min_foe_d = std::min(min_foe_d, d);
            if (can_attack && d >= army.minimum_range && d <= army.maximum_range) {
                crit = std::max(crit, 72);
            } else if (can_move && can_attack &&
                       static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(move_rad) + army.maximum_range) {
                crit = std::max(crit, 62);
            } else if (static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(foe.move_radius) + foe.max_range) {
                crit = std::max(crit, d <= 2 ? 56 : (d == 3 ? 42 : 28));
            } else if (static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(move_rad) + army.maximum_range + 1 &&
                       (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy)) {
                crit = std::max(crit, 54);
            } else if (d <= 4) {
                crit = std::max(crit, 26);
            }
        }

        // 2. Hostile cities / ports / objectives within tactical reach.
        for (const auto& hs : scan.hostile_sites) {
            const int d = position.grid.distance(tid, hs.tile);
            if (d <= move_rad + 1) {
                crit = std::max(crit, 64);
            } else if (static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(move_rad) + army.maximum_range + 1 &&
                       (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy)) {
                crit = std::max(crit, 58);
            } else if (d <= 4) {
                crit = std::max(crit, 34);
            }
        }

        // 3. Threatened own cities / ports / objectives.
        for (const auto& os : scan.own_sites) {
            if (!os.threatened) continue;
            const int d = position.grid.distance(tid, os.tile);
            if (d <= 2) crit = std::max(crit, 58);
            else if (d <= 4) crit = std::max(crit, 30);
        }

        // 4. Wounded unit near combat (needs retreat / unblock / relief).
        if (wounded && min_foe_d <= 4) {
            crit = std::max(crit, 52);
        }

        // 5. High-confidence DBN epistemic contact nearby (strictly via belief).
        for (const auto& ep : scan.epistemic_threats) {
            if (ep.prob_permille >= 450 && position.grid.distance(tid, ep.tile) <= 3) {
                crit = std::max(crit, 24);
            }
        }

        // 6. Active FrontOrder proximity (only within immediate tactical zone <= 4).
        if (order && order->target >= 0 && order->target < position.grid.tile_count()) {
            const int dt = position.grid.distance(tid, order->target);
            if (position.city_industry && order->mission == FrontMission::restore_supply && dt <= move_rad) {
                crit = std::max(crit, 64);
            } else if (dt <= 3 && (min_foe_d <= 5 || !scan.hostile_sites.empty())) {
                crit = std::max(crit, 52);
            } else if (dt <= 4 && min_foe_d <= 6) {
                crit = std::max(crit, 28);
            }
        }

        const bool on_choke = cell.construction.has_value() ||
                              (crit >= 30 && chokepoint_value(position, definitions, tid) >= 8);
        out.push_back({tid, u.identity, crit, UnitAbstractionTier::routine, false, can_move, can_attack, g_res});
        metas.push_back({tid, army.category, u.transported, move_rad, army.minimum_range, army.maximum_range, wounded, on_choke});
    };

    // First pass: walk territory_order & guest_tiles directly (zero formation_tiles vector allocation!).
    for (int tid : nation.territory_order) {
        const auto& cell = position.tiles[static_cast<std::size_t>(tid)];
        if (cell.unit && !cell.guest_country) inspect_own_unit(tid);
    }
    for (int tid : position.guest_tiles) {
        if (position.tiles[static_cast<std::size_t>(tid)].guest_country == country) inspect_own_unit(tid);
    }

    // Second pass: Amphibious Escort + Transport Coupling (Hard Wound #2!) & Chokepoint Swap/Support Coupling.
    const std::size_t n_ready = out.size();
    for (std::size_t i = 0; i < n_ready; ++i) {
        const auto& mi = metas[i];
        const bool i_navy = (mi.cat == ArmyCategory::navy);
        const bool i_embarked = mi.transported && mi.cat != ArmyCategory::navy && mi.cat != ArmyCategory::fort;
        const bool i_coastal_staging = !mi.transported && mi.cat != ArmyCategory::navy &&
            mi.cat != ArmyCategory::fort && nation.transport_technology > 0 &&
            has_adjacent_sea(position, mi.tile);

        if (i_navy || i_embarked || i_coastal_staging) {
            bool near_coastal_target = false;
            for (const auto& hs : scan.hostile_sites) {
                if (hs.is_coastal && position.grid.distance(mi.tile, hs.tile) <= 6) {
                    near_coastal_target = true;
                    break;
                }
            }
            if (!near_coastal_target) {
                for (const auto& foe : scan.visible_enemies) {
                    if (foe.coastal_site && position.grid.distance(mi.tile, foe.tile) <= 6) {
                        near_coastal_target = true;
                        break;
                    }
                }
            }
            if (near_coastal_target) {
                for (std::size_t j = 0; j < n_ready; ++j) {
                    if (i == j) continue;
                    const auto& mj = metas[j];
                    const bool j_navy = (mj.cat == ArmyCategory::navy);
                    const bool j_embarked = mj.transported && mj.cat != ArmyCategory::navy && mj.cat != ArmyCategory::fort;
                    const bool j_coastal_staging = !mj.transported && mj.cat != ArmyCategory::navy &&
                        mj.cat != ArmyCategory::fort && nation.transport_technology > 0 &&
                        has_adjacent_sea(position, mj.tile);
                    const bool pair_ok = (i_navy && (j_embarked || j_coastal_staging)) ||
                                         ((i_embarked || i_coastal_staging) && j_navy);
                    if (pair_ok && position.grid.distance(mi.tile, mj.tile) <= 5) {
                        out[i].amphibious_coupled = true;
                        out[j].amphibious_coupled = true;
                        out[i].criticality = std::max(out[i].criticality, 68);
                        out[j].criticality = std::max(out[j].criticality, 68);
                    }
                }
            }
        }
        // Expedition assignment from FrontOrder also couples escort & transport.
        if (order && out[i].identity != 0 &&
            (out[i].identity == order->expedition_ship || out[i].identity == order->expedition_transport) &&
            order->target >= 0 && position.grid.distance(mi.tile, order->target) <= 8) {
            out[i].amphibious_coupled = true;
            out[i].criticality = std::max(out[i].criticality, 64);
        }
    }

    // Chokepoint swap / adjacent helper propagation from Pivotal units.
    std::vector<int> boosted_crit(n_ready, 0);
    for (std::size_t i = 0; i < n_ready; ++i) boosted_crit[i] = out[i].criticality;
    for (std::size_t i = 0; i < n_ready; ++i) {
        if (out[i].criticality < 50) continue;
        for (std::size_t j = 0; j < n_ready; ++j) {
            if (i == j) continue;
            const int d = position.grid.distance(metas[i].tile, metas[j].tile);
            if (d == 1 && (metas[i].wounded || metas[i].on_choke_or_city || metas[j].wounded || metas[j].on_choke_or_city)) {
                // Adjacent chokepoint swap / unblock pair -> both Pivotal!
                boosted_crit[j] = std::max(boosted_crit[j], 56);
            } else if (d <= 2 && boosted_crit[j] < 32) {
                // Close helper near Pivotal combatant -> Active helper!
                bool near_fight = false;
                for (const auto& foe : scan.visible_enemies) {
                    if (static_cast<std::int64_t>(position.grid.distance(metas[j].tile, foe.tile)) <=
                        static_cast<std::int64_t>(metas[j].move_rad) + metas[j].max_range + 2) {
                        near_fight = true;
                        break;
                    }
                }
                if (near_fight) boosted_crit[j] = std::max(boosted_crit[j], 32);
            }
        }
    }

    const bool asym_disabled = definitions.ai_ablation.asymmetric_abstraction_disabled(country);
    for (std::size_t i = 0; i < n_ready; ++i) {
        out[i].criticality = boosted_crit[i];
        if (asym_disabled) {
            out[i].tier = UnitAbstractionTier::pivotal;
        } else if (out[i].criticality >= 50) {
            out[i].tier = UnitAbstractionTier::pivotal;
        } else if (out[i].criticality >= 20) {
            out[i].tier = UnitAbstractionTier::active;
        } else {
            out[i].tier = UnitAbstractionTier::routine;
        }
    }

    return out;
}

} // namespace

// -----------------------------------------------------------------------------
// Paper #6 Public Implementation: classify_unit_tiers
// -----------------------------------------------------------------------------

std::vector<UnitTierClassification> classify_unit_tiers(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    int country,
    AiSearchBounds bounds,
    const FrontOrder* order,
    std::span<const std::uint8_t> visible,
    const TheaterBeliefState* belief) {
    if (!position.countries.contains(country)) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    const auto scan = scan_board_tactically(position, definitions, country, bounds, vis, belief);
    return classify_unit_tiers_with_scan(position, definitions, country, bounds, order, vis, scan);
}

// -----------------------------------------------------------------------------
// Papers #4, #5, #6 Unified Entry Point: plan_oep_tactical_action
// -----------------------------------------------------------------------------

std::optional<AiPlan> plan_oep_tactical_action(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    const BattleRulesContext& battle,
    int country,
    AiSearchBounds bounds,
    const AiUnitRequest& lead_request,
    const FrontOrder* order,
    std::span<const std::uint8_t> visible,
    const TheaterBeliefState* belief,
    OepClusterDiagnostics* diagnostics,
    const OepClusterConfig& config) {
    if (diagnostics) *diagnostics = OepClusterDiagnostics{};
    if (definitions.ai_ablation.oep_tactics_disabled(country)) return std::nullopt;
    if (!position.countries.contains(country)) return std::nullopt;
    if (!commands_unit(position, country, lead_request.source)) return std::nullopt;

    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }

    const bool asym_disabled = definitions.ai_ablation.asymmetric_abstraction_disabled(country);
    const bool flex_disabled = definitions.ai_ablation.flexible_horizon_disabled(country);

    // Single tactical board scan reused by both A3N tiering and cluster extraction!
    const auto scan = scan_board_tactically(position, definitions, country, bounds, vis, belief);
    const auto tiers = classify_unit_tiers_with_scan(position, definitions, country, bounds, order, vis, scan);
    int n_piv = 0, n_act = 0, n_rou = 0;
    const UnitTierClassification* anchor_cls = nullptr;
    for (const auto& t : tiers) {
        if (t.tier == UnitAbstractionTier::pivotal) ++n_piv;
        else if (t.tier == UnitAbstractionTier::active) ++n_act;
        else ++n_rou;
        if (t.tile == lead_request.source) anchor_cls = &t;
    }
    if (diagnostics) {
        diagnostics->used_asymmetric_abstraction = !asym_disabled;
        diagnostics->anchor_tile = lead_request.source;
        diagnostics->pivotal_units = n_piv;
        diagnostics->active_units = n_act;
        diagnostics->routine_units = n_rou;
    }
    if (!anchor_cls) return std::nullopt;

    // Immediate zero-overhead bypass for Routine units under A3N!
    if (!asym_disabled && anchor_cls->tier == UnitAbstractionTier::routine) {
        if (diagnostics) diagnostics->bypassed_as_routine = true;
        return std::nullopt;
    }

    // Active units only run OEP when coupled to a Pivotal peer or directly engaging a cluster threat.
    if (!asym_disabled && anchor_cls->tier == UnitAbstractionTier::active) {
        bool coupled_to_pivotal = false;
        for (const auto& t : tiers) {
            if (t.tier == UnitAbstractionTier::pivotal &&
                position.grid.distance(anchor_cls->tile, t.tile) <= 4) {
                coupled_to_pivotal = true;
                break;
            }
        }
        if (!coupled_to_pivotal) return std::nullopt;
    }

    // Build L1-resident stack-allocated ClusterContext.
    ClusterContext ctx{};
    if (!build_cluster_context(position, definitions, country, bounds, order, vis, scan, tiers,
                               lead_request.source, asym_disabled, config, ctx)) {
        return std::nullopt;
    }

    const int n_units = ctx.initial_state.friendly_count;
    bool has_any_non_wait = false;
    bool amph_cluster = false;
    for (int f = 0; f < n_units; ++f) {
        if (ctx.action_counts[static_cast<std::size_t>(f)] > 1) has_any_non_wait = true;
        if (ctx.friendly_amphibious[static_cast<std::size_t>(f)]) amph_cluster = true;
    }
    if (!has_any_non_wait) return std::nullopt;

    const std::uint64_t seed = compute_oep_seed(ctx, battle.round);
    SplitMix64 rng{seed};

    if (diagnostics) {
        diagnostics->ran_oep = true;
        diagnostics->amphibious_cluster = amph_cluster;
        diagnostics->cluster_friendly_count = ctx.initial_state.friendly_count;
        diagnostics->cluster_enemy_count = ctx.initial_state.enemy_count;
        diagnostics->cluster_tile_count = ctx.initial_state.tile_count;
        diagnostics->seed_hash = seed;
    }

    // -------------------------------------------------------------------------
    // Paper #4: Cluster-Scoped Online Evolutionary Planning (P = 12, G = 5, E = 4)
    // -------------------------------------------------------------------------
    const int pop_size = std::clamp(config.population_size, 4, 24);
    const int gens = std::clamp(config.generations, 1, 12);
    const int elites = std::clamp(config.elite_count, 1, pop_size / 2);
    const int parent_pool = std::max(2, pop_size / 2); // 50% tournament survival

    std::array<OepGenome, 24> pop{};
    std::array<OepGenome, 24> next_pop{};
    LocalClusterState scratch_s1{};

    auto eval_ply1 = [&](OepGenome& g) {
        const auto m = simulate_ply1_genome(ctx, g, scratch_s1);
        g.ply1_score = m.score;
        g.ply2_delta = 0;
        g.ply3_gain = 0;
        g.total_score = m.score;
        g.has_ply2 = false;
        g.has_ply3 = false;
        if (diagnostics) ++diagnostics->total_ply1_evals;
    };

    // Seeded doctrinal initial population (pop[0..5] doctrinal, pop[6..P-1] diverse).
    pop[0] = make_baseline_greedy_genome(ctx);
    eval_ply1(pop[0]);
    LocalClusterState baseline_s1 = scratch_s1;
    // Evaluate baseline with flexible horizon too so baseline_score is on the exact same scale!
    if (!flex_disabled) {
        evaluate_flexible_horizon(ctx, pop[0], baseline_s1, true, diagnostics);
    }
    const int baseline_total_score = pop[0].total_score;
    if (diagnostics) diagnostics->baseline_score = baseline_total_score;

    for (int i = 1; i < pop_size; ++i) {
        if (i <= 5) {
            pop[static_cast<std::size_t>(i)] = make_doctrinal_genome(ctx, i, rng);
        } else if (i == 6) {
            // Explicit wait-all / defensive hold genome (ensures safe waiting is always in the pool for Paper #5!).
            OepGenome hold{};
            for (int u = 0; u < n_units; ++u) {
                hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                hold.action_idx[static_cast<std::size_t>(u)] = 0;
                hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
            }
            hold.signature = compute_genome_signature(hold, n_units);
            pop[static_cast<std::size_t>(i)] = hold;
        } else if (i == 7) {
            // Artillery/Navy-only fire + everyone else waits/screens (explicit 2-turn breach+hold seed for Paper #5!).
            OepGenome siege_hold{};
            for (int u = 0; u < n_units; ++u) {
                siege_hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                if (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) {
                    int best_ranged = 0;
                    int best_sc = -10;
                    const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                    for (int a = 1; a < cnt; ++a) {
                        const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                        if ((ac.kind == OepActionKind::attack_only || ac.kind == OepActionKind::move_attack) &&
                            ac.prior_score > best_sc) {
                            best_sc = ac.prior_score;
                            best_ranged = a;
                        }
                    }
                    siege_hold.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(best_ranged);
                } else {
                    siege_hold.action_idx[static_cast<std::size_t>(u)] = 0; // Hold / screen!
                }
                siege_hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
            }
            siege_hold.signature = compute_genome_signature(siege_hold, n_units);
            pop[static_cast<std::size_t>(i)] = siege_hold;
        } else {
            // Diverse permuted & action-sampled genomes.
            OepGenome rnd{};
            for (int u = 0; u < n_units; ++u) rnd.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
            for (int u = n_units - 1; u > 0; --u) {
                std::swap(rnd.order[static_cast<std::size_t>(u)],
                          rnd.order[static_cast<std::size_t>(rng.next_int(u + 1))]);
            }
            for (int u = 0; u < n_units; ++u) {
                const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                rnd.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(cnt));
                const int bcnt = ctx.blitz_counts[static_cast<std::size_t>(u)];
                rnd.blitz_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(bcnt));
            }
            repair_genome_choreography(ctx, rnd, rng);
            rnd.signature = compute_genome_signature(rnd, n_units);
            pop[static_cast<std::size_t>(i)] = rnd;
        }
        eval_ply1(pop[static_cast<std::size_t>(i)]);
    }

    auto sort_pop = [&](int count) {
        std::sort(pop.begin(), pop.begin() + count, [](const OepGenome& a, const OepGenome& b) {
            if (a.total_score != b.total_score) return a.total_score > b.total_score;
            if (a.ply1_score != b.ply1_score) return a.ply1_score > b.ply1_score;
            return a.signature < b.signature;
        });
    };

    auto eval_unique_elites_flex = [&](int k_limit) {
        if (flex_disabled || k_limit <= 0) return;
        std::array<std::uint64_t, 8> evaluated_sigs{};
        int eval_cnt = 0;
        for (int i = 0; i < pop_size && eval_cnt < k_limit; ++i) {
            auto& g = pop[static_cast<std::size_t>(i)];
            bool dup = false;
            for (int s = 0; s < eval_cnt; ++s) {
                if (evaluated_sigs[static_cast<std::size_t>(s)] == g.signature) { dup = true; break; }
            }
            if (dup) continue;
            evaluated_sigs[static_cast<std::size_t>(eval_cnt++)] = g.signature;
            if (!g.has_ply2 && !g.has_ply3) {
                (void)simulate_ply1_genome(ctx, g, scratch_s1);
                evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);
            }
        }
    };

    // Always evaluate defensive hold (pop[6]) and siege-hold (pop[7]) with flex horizon if they are strong
    // candidates, plus mid-evolution feedback at Generation 2 so Ply-2/Ply-3 actively steers search!
    sort_pop(pop_size);

    for (int gen = 0; gen < gens; ++gen) {
        if (!flex_disabled && gen == config.ply2_mid_gen) {
            eval_unique_elites_flex(config.ply2_mid_elite_count);
            sort_pop(pop_size);
        }

        // Keep top E elites verbatim.
        for (int e = 0; e < elites; ++e) {
            next_pop[static_cast<std::size_t>(e)] = pop[static_cast<std::size_t>(e)];
        }

        // Generate P - E offspring via 50% tournament selection + OX1 + Action Crossover + 3 Mutations + Repair.
        auto tournament_pick = [&]() -> const OepGenome& {
            const int i1 = rng.next_int(parent_pool);
            const int i2 = rng.next_int(parent_pool);
            return (pop[static_cast<std::size_t>(i1)].total_score >= pop[static_cast<std::size_t>(i2)].total_score)
                ? pop[static_cast<std::size_t>(i1)]
                : pop[static_cast<std::size_t>(i2)];
        };

        for (int i = elites; i < pop_size; ++i) {
            const auto& pa = tournament_pick();
            const auto& pb = tournament_pick();
            OepGenome child = crossover_and_mutate(ctx, pa, pb, rng);
            eval_ply1(child);
            next_pop[static_cast<std::size_t>(i)] = child;
        }

        for (int i = 0; i < pop_size; ++i) pop[static_cast<std::size_t>(i)] = next_pop[static_cast<std::size_t>(i)];
        sort_pop(pop_size);
    }

    // -------------------------------------------------------------------------
    // Paper #5 Final Flexible Horizon Re-Ranking on Top K_elite Unique Elites
    // (PLUS explicit safe-hold & siege-hold & preservation candidates so Ply-2
    // traps can never be pruned out by myopic Ply-1 greediness!)
    // -------------------------------------------------------------------------
    if (!flex_disabled) {
        // First rank by Ply-1 to collect top K_elite unique elites for Ply-2/Ply-3 evaluation.
        std::array<OepGenome, 8> finalists{};
        int fin_count = 0;
        auto push_finalist = [&](const OepGenome& cand) {
            if (fin_count >= 8) return;
            for (int i = 0; i < fin_count; ++i) {
                if (finalists[static_cast<std::size_t>(i)].signature == cand.signature) return;
            }
            finalists[static_cast<std::size_t>(fin_count++)] = cand;
        };

        const int k_el = std::clamp(config.ply2_elite_count, 1, 6);
        for (int i = 0; i < pop_size && fin_count < k_el; ++i) {
            push_finalist(pop[static_cast<std::size_t>(i)]);
        }

        // For small/tactical clusters (<= 3 units), also guarantee preservation/hold/siege-hold get a
        // Ply-2 + Ply-3 check so myopic Ply-1 traps can never prune out safe defensive holds!
        if (n_units <= 3) {
            SplitMix64 eval_rng{seed ^ UINT64_C(0x517cc1b727220a95)};
            push_finalist(make_doctrinal_genome(ctx, 3, eval_rng));
            {
                OepGenome hold{};
                for (int u = 0; u < n_units; ++u) {
                    hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                    hold.action_idx[static_cast<std::size_t>(u)] = 0;
                    hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
                }
                hold.signature = compute_genome_signature(hold, n_units);
                push_finalist(hold);
            }
            {
                OepGenome siege_hold{};
                for (int u = 0; u < n_units; ++u) {
                    siege_hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                    const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                    if (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) {
                        int best_ranged = 0;
                        int best_sc = -10;
                        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                        for (int a = 1; a < cnt; ++a) {
                            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                            if ((ac.kind == OepActionKind::attack_only || ac.kind == OepActionKind::move_attack) &&
                                ac.prior_score > best_sc) {
                                best_sc = ac.prior_score;
                                best_ranged = a;
                            }
                        }
                        siege_hold.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(best_ranged);
                    } else {
                        siege_hold.action_idx[static_cast<std::size_t>(u)] = 0;
                    }
                    siege_hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
                }
                siege_hold.signature = compute_genome_signature(siege_hold, n_units);
                push_finalist(siege_hold);
            }
        }

        for (int i = 0; i < fin_count; ++i) {
            auto& fg = finalists[static_cast<std::size_t>(i)];
            if (fg.ply1_score == std::numeric_limits<int>::min()) {
                eval_ply1(fg);
            }
            if (!fg.has_ply2 && !fg.has_ply3) {
                (void)simulate_ply1_genome(ctx, fg, scratch_s1);
                evaluate_flexible_horizon(ctx, fg, scratch_s1, true, diagnostics);
            }
        }
        std::sort(finalists.begin(), finalists.begin() + fin_count, [](const OepGenome& a, const OepGenome& b) {
            if (a.total_score != b.total_score) return a.total_score > b.total_score;
            if (a.ply1_score != b.ply1_score) return a.ply1_score > b.ply1_score;
            return a.signature < b.signature;
        });
        pop[0] = finalists[0];
    }

    const OepGenome& best = pop[0];
    if (diagnostics) {
        diagnostics->best_ply1_score = best.ply1_score;
        diagnostics->best_ply2_delta = best.ply2_delta;
        diagnostics->best_ply3_gain = best.ply3_gain;
        diagnostics->best_total_score = best.total_score;
    }

    // Count non-wait actions in winning genome.
    int non_wait_actions = 0;
    for (int step = 0; step < n_units; ++step) {
        const std::int8_t u_slot = best.order[static_cast<std::size_t>(step)];
        const auto& act = ctx.actions[static_cast<std::size_t>(u_slot)]
                                     [static_cast<std::size_t>(best.action_idx[static_cast<std::size_t>(u_slot)])];
        if (act.kind != OepActionKind::wait) ++non_wait_actions;
    }
    if (diagnostics) diagnostics->chosen_action_count = non_wait_actions;

    // Extract the FIRST immediately executable non-wait action in `best.order`.
    // (Skipping `wait` entries lets active openers execute first without changing board state!)
    for (int step = 0; step < n_units; ++step) {
        const std::int8_t u_slot = best.order[static_cast<std::size_t>(step)];
        const auto& act = ctx.actions[static_cast<std::size_t>(u_slot)]
                                     [static_cast<std::size_t>(best.action_idx[static_cast<std::size_t>(u_slot)])];
        if (act.kind == OepActionKind::wait) continue;
        if (auto plan = action_to_live_plan(ctx, position, definitions, country, vis, u_slot, act)) {
            if (diagnostics) diagnostics->chosen_lead_tile = plan->source;
            return plan;
        }
    }

    // All cluster units chose `wait`:
    // If there are active enemies or contested hostile cities in the cluster, explicitly return WAIT
    // for `lead_request.source` so we preserve Paper #5 safe holding (and don't fall back into a
    // myopic Ply-1 suicidal capture or premature Turn-1 storm!).
    // Otherwise (no enemies & no hostile cities, e.g. rear unit under A3N-disabled ablation),
    // return nullopt so strategic movement marches the unit toward the front.
    bool has_contested_site = false;
    for (int i = 0; i < ctx.initial_state.tile_count; ++i) {
        const auto& t = ctx.initial_state.tiles[static_cast<std::size_t>(i)];
        if (t.city_value > 0 && t.owner_side == 2) {
            has_contested_site = true;
            break;
        }
    }
    if (ctx.initial_state.enemy_count > 0 || has_contested_site) {
        if (ctx.friendly_can_wait[0]) {
            if (diagnostics) diagnostics->chosen_lead_tile = lead_request.source;
            return AiPlan{-1, lead_request.source, lead_request.source, -1, AiPlanKind::move_or_wait};
        }
    }
    return std::nullopt;
}

} // namespace ew4::rules
