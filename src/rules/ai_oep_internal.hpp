#pragma once
#include "algorithms/random.hpp"
#include "rules/ai_oep_tactics.hpp"
#include "search/adversary.hpp"
#include "search/evolution.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace ew4::rules::oep_detail {

inline constexpr int kMaxClusterFriendly = 8;
inline constexpr int kMaxClusterSpentFriendly = 4;
inline constexpr int kMaxClusterEnemy = 12;
inline constexpr int kMaxClusterStaticAllies = 16;
inline constexpr int kMaxClusterTiles = 96;
inline constexpr int kMaxUnitActions = 12;
inline constexpr int kMaxBlitzOptions = 4;
inline constexpr int kMaxEpistemicThreats = 12;
inline constexpr int kHashTableSize = 256; // Power of 2 > 2 * kMaxClusterTiles

// Local fog-safe SplitMix64 PRNG — never touches BattleRandom / PlatformRandom / StrategyRandom.
using algorithms::SplitMix64;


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

// Pressure still affects defense and relief. Possible entry is a conservative
// risk estimate, not a guarantee of a legal route or a capture this turn.
enum class SiteThreat : std::uint8_t { none, pressure_only, possible_entry };

struct ScannedOwnSite {
    int tile = -1;
    int value = 0;
    SiteThreat threat = SiteThreat::none;
    bool threatened() const noexcept { return threat != SiteThreat::none; }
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
    bool surge_entry = false;
    bool is_filler = false;
    bool is_city_relief = false;
};

struct BlitzOption {
    OepActionKind kind = OepActionKind::wait; // wait = none, move_only = occupy, attack_only = 2nd attack
    std::int8_t dest_idx = -1;                // landing_idx (move_only) or target_idx (attack_only)
    std::int8_t target_enemy_slot = -1;
    std::int8_t via_tile_idx = -1; // Same route prerequisite as a primary move.
};

struct SimTile {
    bool operator==(const SimTile&) const = default;
    std::int32_t world_tile = -1;
    // Only sides 1, 2 and 3 have an indexed actor or ally. A visible enemy
    // outside the actor budget occupies space, without a slot or a turn.
    static constexpr std::int8_t static_foe = 4;
    static constexpr std::int8_t bystander = 5; // visible, may support an ally, takes no simulated turn
    std::int8_t occupant_side = 0;   // 0 empty, 1 friendly cluster, 2 enemy cluster, 3 static ally, 4 static foe
    bool hostile_occupant() const noexcept { return occupant_side == 2 || occupant_side == static_foe; }
    std::int8_t occupant_slot = -1;
    std::int8_t owner_side = 0;      // 0 none/neutral, 1 friendly, 2 hostile, 3 allied non-self
    std::uint8_t host = 0, force = 0; // Local country keys, zero means unowned.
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
    SiteThreat initial_site_threat = SiteThreat::none;
    bool transfer_disrupts = false;
    std::int16_t supply_value = 0;
    std::int16_t city_value = 0;
    std::int16_t choke_val = 0;
    std::uint8_t river_edges = 0;
    std::uint8_t bridge_edges = 0;
    std::uint8_t sea_blocked_edges = 0;
    std::uint8_t active_nbr_mask = 0;
    std::uint8_t ext_friendly_unit_mask = 0;
    std::uint8_t ext_hostile_unit_mask = 0;
    std::uint8_t ext_friendly_trench_mask = 0;
    std::uint8_t ext_hostile_trench_mask = 0;
    std::array<std::int8_t, 6> nbr{-1, -1, -1, -1, -1, -1};
};

struct SimUnit {
    bool operator==(const SimUnit&) const = default;
    std::int8_t tile_idx = -1;
    std::int8_t start_tile_idx = -1;
    std::int16_t strength = 0;
    std::int16_t max_strength = 100;
    std::int16_t movement = 0;
    std::int16_t max_movement = 0; // Projected reset, conditional on supply for our own continuation.
    std::int16_t isolated_reset = -1; // Our alternative after this turn's settlement, if relevant.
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
    OrdnanceId equipment = OrdnanceId::none;
    bool alive = true;
    bool attack_blocked = false;
    bool recovery_requested = false;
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
    std::int16_t reference_movement = 0; // Nominal range used to build the original action menu.
};

struct StaticAlly {
    bool operator==(const StaticAlly&) const = default;
    std::int8_t tile_idx = -1;
    ArmyCategory category = ArmyCategory::infantry;
};

struct LocalClusterState {
    bool operator==(const LocalClusterState&) const = default;
    int tile_count = 0;
    int friendly_count = 0;
    int spent_friendly_count = 0;
    int enemy_count = 0;
    int static_ally_count = 0;
    std::array<SimTile, kMaxClusterTiles> tiles{};
    std::array<SimUnit, kMaxClusterFriendly> friendlies{};
    std::array<SimUnit, kMaxClusterSpentFriendly> spent_friendlies{};
    std::array<SimUnit, kMaxClusterEnemy> enemies{};
    std::array<StaticAlly, kMaxClusterStaticAllies> static_allies{};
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

enum class FieldKnowledge : std::uint8_t { unknown, prior_only, posterior, visible };
struct WaveCost { std::uint8_t march = 0, defense = 0, entropy = 0; };
struct WaveNode {
    int distance = -1, parent = -1;
    int march = 0, defense = 0, entropy = 0;
    FieldKnowledge knowledge = FieldKnowledge::unknown;
};
struct RootPotential {
    static constexpr int quantum = 1024;
    std::array<std::uint16_t, kMaxClusterTiles> potential{};
    std::array<WaveNode, kMaxClusterTiles> nodes{};
    std::array<std::int8_t, kMaxClusterFriendly> starts{}, weights{};
    int slots = 0, weight_sum = 0, lambda = 0;
};
struct LeafEndpoints {
    std::array<std::int8_t, kMaxClusterFriendly> tile{};
    int horizon = 1;
};
using WaveEdges = std::array<std::array<WaveCost, 6>, kMaxClusterTiles>;
void reverse_wavefront(const LocalClusterState&, const WaveEdges&, int target, RootPotential&) noexcept;
int wavefront_lambda(float defense) noexcept;
LeafEndpoints leaf_endpoints(const RootPotential&, const LocalClusterState&, int horizon) noexcept;
std::int64_t potential_numerator(const RootPotential&, const LeafEndpoints&) noexcept;
std::int64_t wavefront_key(const RootPotential&, int base, std::int64_t numerator) noexcept;

// One row per known country, one bit per mover (own country and visible enemy slots).
// Simulated captures change the host key, never this decision's diplomatic relations.
struct LocalPassage {
    static_assert(kMaxClusterEnemy < 16 && 2 * kMaxClusterTiles + 1 < 256);
    struct Rights {
        std::uint16_t transit = 0, hostile = 0, allied = 0, actors = 0;
    };
    bool theater_diplomacy = false;
    std::array<Rights, 2 * kMaxClusterTiles + 2> rights{};
    bool allied_hosts(const SimTile& a, const SimTile& b, bool initially_linked) const noexcept {
        if (!a.host || !b.host) return false;
        if (a.host == b.host) return true;
        const auto& x = rights[a.host];
        const auto& y = rights[b.host];
        if (x.actors) return (x.actors & y.allied) != 0;
        if (y.actors) return (y.actors & x.allied) != 0;
        return initially_linked;
    }
    bool allied_forces(const SimTile& a, const SimTile& b) const noexcept {
        return a.force && b.force &&
               (a.force == b.force || (rights[a.force].actors & rights[b.force].allied));
    }
    bool may_enter(const SimTile& tile, unsigned bit) const noexcept {
        const auto& r = rights[tile.host];
        return !theater_diplomacy || !tile.host || ((r.transit | r.hostile) & bit);
    }
    bool supplies_our_force(const SimTile& tile) const noexcept {
        // A simulated capture updates the host. Entry against an enemy alone grants no supply.
        return theater_diplomacy ? (rights[tile.host].transit & 1u) != 0
                                 : tile.owner_side == 1 || tile.owner_side == 3;
    }
};

// Ownership only changes to a moving country. For other pairs keep the
// original neighbors' affiliation. Outer neighbors cannot move in a rollout.
struct LocalRelations {
    struct Contact {
        std::uint16_t enemies = 0, allies = 0;
    };
    std::array<std::uint8_t, kMaxClusterTiles> original_links{}, row{};
    std::vector<std::array<Contact, 6>> outside;
    void reset() {
        original_links.fill(0);
        row.fill(0);
        outside.clear();
    }
    Contact& record(int i, int direction) {
        if (!row[i]) {
            outside.emplace_back();
            row[i] = static_cast<std::uint8_t>(outside.size());
        }
        return outside[row[i] - 1][direction];
    }
    Contact at(int i, int direction) const noexcept {
        return row[i] ? outside[row[i] - 1][direction] : Contact{};
    }
};

// Equipment follows the unit through the simulation. Recipient bit zero is
// our force, bits 1..12 correspond to the visible enemy slots.
struct LocalEquipmentSupport {
    struct Bonus {
        int attack = 0, defense = 0;
        std::uint16_t recipients = 0;
    };
    struct Boundary {
        int destination;
        Bonus bonus;
    };
    std::array<Bonus, kMaxClusterTiles> by_origin{};
    std::vector<Boundary> boundary;
    bool any = false;
};

struct ClusterContext {
    LocalEquipmentSupport support{};
    LocalPassage passage{};
    std::array<bool, kMaxClusterTiles> observed{};
    std::array<bool, kMaxClusterEnemy> screen_range{};
    LocalRelations relations{};
    RootPotential root_potential{};
    struct SurgeSeed {
        int reserve = -1, vanguard = -1, prep = -1;
        int entry_action = -1, attack_action = -1, prep_action = -1, blitz = 0;
        int approach = -1, target = -1, vanguard_end = -1, path_size = 0, budget = 0;
        std::array<std::int8_t, kMaxClusterTiles> path{};
        std::array<int, kMaxClusterTiles> cost{};
    } surge{};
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
    bool theater_rollout = false;
    int inf_move_cost = 2;
    // Terrain is immutable over a rollout. Keep its exact price out of the
    // state copied for every genome and every reply.
    std::array<int, kMaxClusterTiles> terrain_costs{};
    bool has_free_land = false;
    DoctrineWeightProfile doctrine{};
    float w_off = 1.0f;
    float w_def = 1.0f;
    float w_siege = 1.0f;
    float w_flank = 1.0f;
    float w_amph = 1.0f;

    WorldToLocalMap tile_map{};
    LocalClusterState initial_state{};

    std::array<int, kMaxClusterEnemy> enemy_turn{};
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

struct ForecastExchange {
    int dealt = 0, taken = 0;
};

// One mover, one immutable input state. All targets at the same landing
// share the transition. A change to the input ends this object's lifetime.
class LandingPreview {
    const ClusterContext& ctx_;
    const LocalClusterState& root_;
    std::int8_t side_, slot_;
    std::int8_t landing_ = -1;
    std::optional<LocalClusterState> moved_;
    const LocalClusterState* project(std::int8_t landing) noexcept;

  public:
    LandingPreview(const ClusterContext& ctx, const LocalClusterState& root, std::int8_t side, int slot) noexcept
        : ctx_(ctx), root_(root), side_(side), slot_(static_cast<std::int8_t>(slot)) {}
    bool can_attack_from(std::int8_t landing) noexcept { return project(landing) != nullptr; }
    std::optional<ForecastExchange> forecast(std::int8_t landing, std::int8_t target,
                                             bool allow_setup = false) noexcept;
};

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


struct OepGenome {
    std::array<std::int8_t, kMaxClusterFriendly> order{};
    std::array<std::int8_t, kMaxClusterFriendly> action_idx{};
    std::array<std::int8_t, kMaxClusterFriendly> blitz_idx{};
    int ply1_score = std::numeric_limits<int>::min();
    std::int64_t rank_key = std::numeric_limits<std::int64_t>::min();
    std::int64_t potential_delta = 0;
    int ply2_delta = 0;
    int ply3_gain = 0;
    int total_score = std::numeric_limits<int>::min();
    bool has_ply2 = false;
    bool has_ply3 = false;
    std::uint64_t signature = 0;
};


// Evaluation identity is local to one immutable cluster and one action table.
// Preserve the original genome (including idle slots) for crossover, U and ties.
using OepEvaluationKey = std::array<std::uint16_t, kMaxClusterFriendly>;

enum class OepIdentity { genome, active_orders, simulation, reply };
constexpr std::uint16_t kBlockedOpener = 0x8000;

// Mirror only unconditional control flow in simulate_ply1_genome. Leave
// conditional choices distinct even when a particular forecast misses a kill.
inline bool blitz_can_change_rollout(const OepAction& first, const BlitzOption& next, int origin) noexcept {
    if (first.kind == OepActionKind::move_only) return false;
    // A blitz runs immediately after the original defender was removed.
    if (next.kind == OepActionKind::attack_only) return next.dest_idx != first.target_idx;
    // A successful relocation spends movement. It can still permit a strike.
    return next.kind != OepActionKind::move_only || first.kind != OepActionKind::move_attack ||
           first.landing_idx == origin;
}

inline OepEvaluationKey evaluation_key(const ClusterContext& ctx, const OepGenome& g,
                                       OepIdentity identity) noexcept {
    static_assert(kMaxClusterFriendly <= 8 && kMaxUnitActions <= 16 && kMaxBlitzOptions <= 16);
    OepEvaluationKey key{};
    int length = 0;
    for (int i = 0; i < ctx.initial_state.friendly_count; ++i) {
        const int u = g.order[i];
        const int a = g.action_idx[u];
        int follow = g.blitz_idx[u];
        if (identity != OepIdentity::genome) {
            const auto& action = ctx.actions[u][a];
            if (action.kind == OepActionKind::wait) continue;
            if (identity == OepIdentity::simulation || identity == OepIdentity::reply) {
                // Only an initial run of blocked moves is known to leave
                // the board untouched. One marker per penalty, never a wait.
                const auto& root = ctx.initial_state;
                const auto& unit = root.friendlies[u];
                const int dst = action.landing_idx;
                if (identity == OepIdentity::reply && action.requires_vacant_landing && !action.surge_entry &&
                    (length == 0 || key[length - 1] == kBlockedOpener) &&
                    (action.kind == OepActionKind::move_only || action.kind == OepActionKind::move_attack) &&
                    unit.alive && unit.tile_idx >= 0 && dst != unit.tile_idx && dst >= 0 && dst < root.tile_count &&
                    root.tiles[dst].occupant_side != 0) {
                    key[length++] = kBlockedOpener;
                    continue;
                }
                if (follow > 0 && !blitz_can_change_rollout(action, ctx.blitz_options[u][follow], unit.tile_idx))
                    follow = 0;
            }
        }
        key[length++] = static_cast<std::uint16_t>(((u + 1) << 8) | (a << 4) | follow);
    }
    return key;
}

inline search::RefillCount refill_oep_finalists(const ClusterContext& ctx, std::array<OepGenome, 8>& finalists,
                                                 int count, int ordinary, std::span<const OepGenome> candidates,
                                                 OepIdentity identity) noexcept {
    return search::refill_finalists(finalists, count, ordinary, candidates,
                                    [&](const OepGenome& g) { return evaluation_key(ctx, g, identity); },
                                    [](const OepGenome& a, const OepGenome& b) { return a.signature < b.signature; });
}

struct OepEvaluationCache {
    struct Entry {
        OepEvaluationKey key{};
        OepGenome result;
    };
    // One baseline, at most 24 mid-generation elites, and at most 8 finalists.
    static constexpr std::size_t max_deep = 1 + 24 + 8;
    std::array<Entry, max_deep> deep;
    int count = 0;
    // Direct-mapped shallow cache. A collision only causes recomputation.
    std::array<Entry, 32> shallow;
    std::array<std::uint8_t, 32> recent{};

    static void copy_scores(OepGenome& dst, const OepGenome& src) noexcept {
        dst.ply1_score = src.ply1_score;
        dst.ply2_delta = src.ply2_delta;
        dst.ply3_gain = src.ply3_gain;
        dst.total_score = src.total_score;
        dst.rank_key = src.rank_key;
        dst.potential_delta = src.potential_delta;
        dst.has_ply2 = src.has_ply2;
        dst.has_ply3 = src.has_ply3;
    }

    const OepGenome* lookup(const OepEvaluationKey& key) const noexcept {
        for (int i = 0; i < count; ++i) {
            if (deep[i].key == key) return &deep[i].result;
        }
        return nullptr;
    }

    bool restore(const OepEvaluationKey& key, OepGenome& g) const noexcept {
        const auto* result = lookup(key);
        if (!result) return false;
        copy_scores(g, *result);
        return true;
    }

    // Two different blocked leaders can leave exactly the same position
    // and incur the same penalty. Share their reply only when requested.
    bool restore_blocked_reply(const ClusterContext& ctx, OepGenome& g) const noexcept {
        const auto key = evaluation_key(ctx, g, OepIdentity::reply);
        if (key[0] != kBlockedOpener) return false;
        for (int i = 0; i < count; ++i) {
            if (evaluation_key(ctx, deep[i].result, OepIdentity::reply) != key) continue;
            copy_scores(g, deep[i].result);
            return true;
        }
        return false;
    }

    // Called once, after the original parent, finalist and deferred requests.
    // Each removed record frees exactly one slot, even across multiple stages.
    void fold_blocked_replies(const ClusterContext& ctx) noexcept {
        const int requests = count;
        count = 0;
        for (int i = 0; i < requests; ++i) {
            const auto key = evaluation_key(ctx, deep[i].result, OepIdentity::reply);
            if (lookup(key)) continue;
            deep[count++] = {key, deep[i].result};
        }
    }

    Entry& shallow_slot(const OepEvaluationKey& key, const OepEvaluationKey* orders = nullptr) noexcept {
        const auto index = [&](const OepEvaluationKey& k) {
            unsigned hash = 0;
            for (auto x : k) hash = (hash ^ x) * 16777619u;
            return (hash ^ (hash >> 16)) % shallow.size();
        };
        if (!orders) return shallow[index(key)];

        // Write to the original address so merging moves cannot evict an
        // unrelated result sooner. The hint may be stale. Verify the full key.
        const auto home = index(*orders);
        auto& slot = shallow[home];
        auto& hint = recent[index(key)];
        const auto& other = shallow[hint];
        if (slot.key != key && other.key == key) slot = other;
        hint = static_cast<std::uint8_t>(home);
        return slot;
    }

    void remember(const OepEvaluationKey& key, const OepGenome& g) noexcept {
        if (count < static_cast<int>(deep.size())) deep[count++] = {key, g};
    }
};

// A parent keeps its complete genes and evaluation history. Only the rank
// used for inheritance and tournaments reflects an already known response.
struct OepParent {
    const OepGenome* genome;
    std::int64_t rank;
    OepEvaluationKey key{};

    bool operator<(const OepParent& other) const noexcept {
        if (rank != other.rank) return rank > other.rank;
        if (genome->ply1_score != other.genome->ply1_score) return genome->ply1_score > other.genome->ply1_score;
        // A borrowed improvement must not displace an equally ranked
        // incumbent and turn its paid evaluation into a new request.
        const bool promoted = rank > genome->rank_key;
        const bool other_promoted = other.rank > other.genome->rank_key;
        if (promoted != other_promoted) return other_promoted;
        return genome->signature < other.genome->signature;
    }
};

// The population is sorted by the stored scores. Return a temporary view
// for inheritance, leaving the evaluated proposals and the refill ledger intact.
void rank_oep_parents(const ClusterContext& ctx, std::span<const OepGenome> population,
                      const OepEvaluationCache* cache, OepIdentity identity,
                      std::span<OepParent> parents, int elites, int pool) noexcept;

struct Ply1SimMetrics {
    int score = 0;
    int friendly_splash_pen = 0;
    int durability_tiers_breached = 0;
    int blitz_kills = 0;
    int illegal_wait_degrades = 0;
};


// --- ai_oep_scan.cpp ---
bool tile_in_bounds(const HexGrid& grid, AiSearchBounds bounds, int tile) noexcept;
bool has_adjacent_sea(const CombatSnapshot& board, int tile) noexcept;
int site_strategic_value(const CombatTileSnapshot& tile) noexcept;
int estimate_move_hex_radius(const CombatSnapshot& board, const CombatDefinitions& defs,
                             int tile, const CombatUnitSnapshot& unit) noexcept;
int equipment_bonus_safe(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                         int function, std::optional<ArmyCategory> target);
// Nominal profile for geometric heuristics (including G). Not a turn settlement.
int unit_max_movement_value(const CombatDefinitions& defs, const CombatUnitSnapshot& unit);
BoardTacticalScan scan_board_tactically(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                        int country, AiSearchBounds bounds, std::span<const std::uint8_t> vis,
                                        const TheaterBeliefState* belief);
std::vector<UnitTierClassification> classify_unit_tiers_with_scan(
    const CombatSnapshot& position, const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    const FrontOrder* order, std::span<const std::uint8_t> vis, const BoardTacticalScan& scan);

// --- ai_oep_sim.cpp ---
double objective_value(const ClusterContext& ctx, const LocalClusterState& state) noexcept;
bool preserving_force(const ClusterContext& ctx) noexcept;
bool vulnerable_corps(const SimUnit& unit) noexcept;
int mission_progress(const ClusterContext& ctx, const SimUnit& unit, int source_idx, int landing_idx) noexcept;
int sim_damage_roll_count(const SimUnit& u) noexcept;
int sim_effective_morale(const SimUnit& u) noexcept;
bool sim_is_trench_or_bunker(std::int8_t inst) noexcept;
bool sim_is_connected_trench(const ClusterContext& ctx, const LocalClusterState& st, int idx) noexcept;
bool sim_dir_has_enemy_unit(const ClusterContext& ctx, const LocalClusterState& st, int idx, int dir, std::int8_t side) noexcept;
bool sim_flank_support(const ClusterContext& ctx, const LocalClusterState& st, int target, int approach,
                       int vacated, std::int8_t defender_side) noexcept;
bool sim_has_opposed_enemies(const ClusterContext& ctx, const LocalClusterState& st, int idx, std::int8_t side) noexcept;
bool sim_is_surrounded(const ClusterContext& ctx, const LocalClusterState& st, int idx, std::int8_t side) noexcept;
void sim_update_unit_morale_at(const ClusterContext& ctx, LocalClusterState& st, int idx) noexcept;
void sim_update_neighbor_morale(const ClusterContext& ctx, LocalClusterState& st, int center_idx) noexcept;
float sim_tile_defense_reduction(const ClusterContext& ctx, const LocalClusterState& st, int target_idx,
                                 ArmyCategory source_cat, bool ignore_construction,
                                 const SimUnit& defender) noexcept;
int sim_expected_one_way_damage(const ClusterContext& ctx, const LocalClusterState& st, int src_idx,
                                int dst_idx, const SimUnit& src, const SimUnit& dst,
                                std::int8_t src_side, std::int8_t dst_side, bool is_counterattack) noexcept;
bool sim_counterattack_eligible(const ClusterContext& ctx, const LocalClusterState& st, int src_idx,
                                int dst_idx, const SimUnit& src, const SimUnit& dst) noexcept;
void sim_apply_structure_wear(const ClusterContext& ctx, SimTile& dst_tile,
                              const SimUnit& attacker, int dealt) noexcept;
bool sim_execute_move(const ClusterContext& ctx, LocalClusterState& st,
                      std::int8_t side, std::int8_t slot, std::int8_t dst_idx) noexcept;
SimAttackOutcome sim_execute_attack(const ClusterContext& ctx, LocalClusterState& st,
                                    std::int8_t atk_side, std::int8_t atk_slot, std::int8_t dst_idx) noexcept;
int sim_reachable_vacant_tiles(const ClusterContext& ctx, const LocalClusterState& st, const SimUnit& u,
                               std::int8_t mover_side,
                               std::array<std::int8_t, kMaxClusterTiles>& out_tiles) noexcept;
int unit_kill_value(const SimUnit& u) noexcept;

void prepare_surge_seed(ClusterContext&, const CombatSnapshot&, const CombatDefinitions&, int round,
                        const FrontOrder*, std::span<const std::uint8_t>, const OepClusterConfig&);
bool make_surge_seed(const ClusterContext&, OepGenome&) noexcept;
int place_surge_seed(const ClusterContext&, std::span<OepGenome>) noexcept;
bool retains_surge_sequence(const ClusterContext&, const OepGenome&) noexcept;
bool surge_path_open(const ClusterContext&, const LocalClusterState&) noexcept;
void build_root_potential(ClusterContext&, const CombatSnapshot&, const CombatDefinitions&, int round,
                          const FrontOrder*, std::span<const std::uint8_t>, const TheaterBeliefState*);
void rank_wavefront_leaf(const RootPotential&, OepGenome&, const LeafEndpoints&) noexcept;

// --- ai_oep_rollout.cpp ---
std::uint64_t compute_genome_signature(const OepGenome& g, int n_units) noexcept;
// Wounded-unit station component only. Supply after all movements is
// conditional. This cannot spend a workshop balance or restore strength.
int projected_station_recovery(const ClusterContext&, const SimUnit&, const SimTile&) noexcept;
Ply1SimMetrics simulate_ply1_genome(const ClusterContext& ctx, const OepGenome& g,
                                    LocalClusterState& out_state) noexcept;
bool ply2_has_active_threat(const ClusterContext& ctx, const LocalClusterState& s1) noexcept;
bool ply3_has_continuation_opportunity(const ClusterContext& ctx, const LocalClusterState& s2) noexcept;
// Decision-local, one entry per endpoint. Keys describe only the
// optimistic supply network, not a state, action or full settlement.
// Destinations are one-based. Zero means stationary. A negative first
// entry relaxes every territorial restriction (e.g. possible transfers).
using SupplyMoves = std::array<std::int8_t, kMaxClusterFriendly>;
struct SupplyMemo {
    struct Result {
        std::uint16_t occupied = 0, screens = 0;
        SupplyMoves moves{};
        std::optional<bool> possible;
    };
    std::array<Result, kMaxClusterTiles> at{};
};
// Pass a fresh ply-one result and a distinct output. The memo belongs
// exclusively to this decision and its fixed observation.
void prepare_opponent_state(const ClusterContext& ctx, const LocalClusterState& first,
                            LocalClusterState& state, SupplyMemo* memo) noexcept;
int simulate_ply2_opponent_turn(const ClusterContext& ctx, const LocalClusterState& s1,
                                LocalClusterState& s2, SupplyMemo* memo = nullptr) noexcept;
int simulate_ply3_friendly_continuation(const ClusterContext& ctx, const LocalClusterState& s2,
                                        LeafEndpoints* leaf = nullptr) noexcept;
struct OepContinuation : search::LastContinuation<LocalClusterState, LeafEndpoints> {
    SupplyMemo supply;
};
void evaluate_flexible_horizon(const ClusterContext& ctx, OepGenome& g, const LocalClusterState& s1,
                               bool allow_flex, OepClusterDiagnostics* diag,
                               OepContinuation* previous = nullptr) noexcept;

// --- ai_oep_cluster.cpp ---
SimUnit make_sim_unit(const CombatSnapshot& board, const CombatDefinitions& defs, int world_tile,
                      std::int8_t local_idx, const CombatUnitSnapshot& u, int owner_country,
                      bool is_friendly_side, bool garrison_reserved, bool theater_rollout = false);
void build_unit_portfolio(ClusterContext& ctx, int u_slot, const CombatSnapshot& position,
                          const CombatDefinitions& definitions, int country,
                          std::span<const std::uint8_t> vis, int max_actions,
                          const MovementSearch* cached_reach);
void apply_commander_style(ClusterContext& ctx, const CommanderSnapshot& commander);
bool build_cluster_context(const CombatSnapshot& position, const CombatDefinitions& definitions,
                           int country, AiSearchBounds bounds, const FrontOrder* order,
                           std::span<const std::uint8_t> vis, const BoardTacticalScan& scan,
                           const std::vector<UnitTierClassification>& tiers, int anchor_tile,
                           bool asymmetric_disabled, const OepClusterConfig& config, ClusterContext& ctx);

// --- ai_oep_clearance.cpp ---
bool impossible_entry(const ClusterContext& ctx, int mover, const OepAction& action) noexcept;
// True only when a winning review replaced an action in the table.
bool review_vacant_moves(ClusterContext& ctx, std::span<const std::uint8_t> visible,
                         unsigned saved_first, unsigned saved_extensions, OepGenome& incumbent,
                         LocalClusterState& scratch, OepClusterDiagnostics* diagnostics);

// --- ai_oep_search.cpp ---
void repair_genome_choreography(const ClusterContext& ctx, OepGenome& g, SplitMix64& rng) noexcept;
OepGenome make_baseline_greedy_genome(const ClusterContext& ctx) noexcept;
OepGenome make_doctrinal_genome(const ClusterContext& ctx, int doctrine_seed, SplitMix64& rng) noexcept;
OepGenome crossover_and_mutate(const ClusterContext& ctx, const OepGenome& pa, const OepGenome& pb,
                               SplitMix64& rng) noexcept;
std::uint64_t compute_oep_seed(const ClusterContext& ctx, int round) noexcept;
std::optional<AiPlan> action_to_live_plan(const ClusterContext& ctx, const CombatSnapshot& position,
                                          const CombatDefinitions& definitions, int country,
                                          std::span<const std::uint8_t> vis, int u_slot, const OepAction& act);

} // namespace ew4::rules::oep_detail
