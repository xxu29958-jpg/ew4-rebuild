#include "rules/ai_oep_internal.hpp"
#include "algorithms/connection.hpp"
#include "rules/field_supply.hpp"
#include "rules/supply_travel.hpp"

namespace ew4::rules::oep_detail {
namespace {
constexpr int land = theater_land_supply_limit;
constexpr int sea = theater_sea_supply_limit;
static_assert(0 < land && land <= sea && kMaxClusterEnemy <= 16);

// A query is conditional on the completed first ply, not the opponent's
// reply. Only visible tracked enemies have simulated turns. In this ply
// they may lose a screen or disappear but cannot move.

// A route can transfer the destination and the neighbourhood of every
// intermediate land step. A casualty or loss of a sustaining building
// could entail a wider country transfer, so retain the broader graph.
// Only active slots can move. A follow-up after a stationary strike may
// spend the original movement but there is no second relocation.
SupplyMoves relocations(const ClusterContext& ctx, const LocalClusterState& st) noexcept {
    static_assert(kMaxClusterTiles <= 127);
    const SupplyMoves any{-1};
    const auto& base = ctx.initial_state;
    if (st.enemy_count != base.enemy_count || st.friendly_count < base.friendly_count) return any;
    for (int i = 0; i < st.enemy_count; ++i)
        if (!st.enemies[i].alive) return any;
    SupplyMoves result{};
    for (int i = 0; i < st.friendly_count; ++i) {
        const auto& u = st.friendlies[i];
        if (!u.alive || u.tile_idx < 0 || u.tile_idx >= st.tile_count) return any;
        if (i >= base.friendly_count || u.tile_idx == base.friendlies[i].tile_idx) continue;
        const int id = st.tiles[u.tile_idx].world_tile;
        if (id < 0 || id >= ctx.grid.tile_count() || ctx.tile_map.find(id) != u.tile_idx) return any;
        const auto& dst = ctx.board->tiles[id];
        if (dst.construction && dst.construction->type != 4 && dst.country &&
            *dst.country != ctx.country && can_claim_territory(*ctx.board, ctx.country, dst)) return any;
        result[i] = static_cast<std::int8_t>(u.tile_idx + 1);
    }
    return result;
}

// An expensive first step can overspend. Such a path stops immediately.
// A route with an interior step cannot do this. The first free edge may
// occur AFTER the last paid step. Check up to B+1 even outside the cluster.
int hop_limit(const ClusterContext& ctx, const SimUnit& u, int from) noexcept {
    const auto& grid = ctx.grid;
    const int budget = u.transported && ctx.board->tiles[from].terrain_id == 1 ? 2 : u.movement;
    if (budget <= 0 || budget >= 120) return -1;
    if (u.category == ArmyCategory::navy) return 1; // No land intermediate.
    if (u.category == ArmyCategory::infantry || u.geography) {
        if (ctx.inf_move_cost <= 0) return -1;
        return u.transported ? budget : std::max(1, budget / ctx.inf_move_cost);
    }
    if (budget > sea) return -1; // Bound scanning work without bounding the route.
    const int reach = budget + 1;
    const int row = from / grid.width, col = from % grid.width;
    int price = u.transported ? 1 : budget;
    for (int y = std::max(0, row - reach); y <= std::min(grid.height - 1, row + reach); ++y) {
        for (int dx = -reach; dx <= reach; ++dx) {
            int x = col + dx;
            if (x < 0 || x >= grid.width) {
                if (!grid.wrap_east_west) continue;
                x = (x % grid.width + grid.width) % grid.width;
            }
            const auto& t = ctx.board->tiles[y * grid.width + x];
            if (!t.active || t.terrain_id == 1) continue;
            if (t.movement_cost <= 0) return -1;
            price = std::min(price, t.movement_cost);
        }
    }
    return budget / price;
}

// OrderedLeg discovers direct neighbours first. With the same destination
// fee an indirect route cannot strictly improve the label. An unbridged
// river or change of shore can replace the terminal fee by a full budget.
// A free prefix followed by this override could even improve an overspend.
// Terrain and rights are those of the particular movement query. We need
// no knowledge of which neighbouring units still occupy their tiles.
bool direct_only(const ClusterContext& ctx, const SimUnit& u, int from, int to, int hops) noexcept {
    const auto& dest = ctx.board->tiles[to];
    if ((ctx.board->tiles[from].terrain_id == 1) != (dest.terrain_id == 1)) return false;
    const auto& b = dest.bridge_edges;
    const auto river = dest.river_edges & ~(b[0] | b[1] | b[2]);
    if (hops < 0 && (river || u.transported)) return false;
    const auto neighbors = ctx.grid.neighbors(to);
    for (int i = 0; i < 6; ++i) {
        if (neighbors[i] == from && !(river & (1u << i)) &&
            (dest.terrain_id != 1 || !(dest.sea_blocked_edges & (1u << i)))) return true;
    }
    return false;
}

struct Footprint {
    struct Leg { int from, to, hops; };
    std::array<Leg, kMaxClusterFriendly> legs{};
    int count = 0;
    bool open;

    Footprint(const ClusterContext& ctx, const SupplyMoves& moves) noexcept : open(moves[0] < 0) {
        if (open) return;
        const auto& base = ctx.initial_state;
        for (int i = 0; i < base.friendly_count; ++i) {
            if (!moves[i]) continue;
            const auto& u = base.friendlies[i];
            const int from = base.tiles[u.tile_idx].world_tile;
            const int to = base.tiles[moves[i] - 1].world_tile;
            const int hops = hop_limit(ctx, u, from);
            legs[count++] = {from, to, direct_only(ctx, u, from, to, hops) ? 1 : hops};
        }
    }

    bool may_change(const ClusterContext& ctx, int id) const noexcept {
        if (open) return true;
        const auto& t = ctx.board->tiles[id];
        if (!count || !can_claim_territory(*ctx.board, ctx.country, t)) return false;
        // Never consult unobserved occupation or objective markers here.
        const bool area = t.terrain_id != 1 && (!t.construction || t.construction->type == 4);
        for (int i = 0; i < count; ++i) {
            const auto [from, to, hops] = legs[i];
            if (id == to) return true;
            if (area && (hops < 0 || algorithms::possible_interior_effect(
                    hops, ctx.grid.distance(from, id), ctx.grid.distance(id, to), 1))) return true;
        }
        return false;
    }
};

struct Obstacles {
    SupplyMoves moves{};
    std::uint16_t occupied = 0, screens = 0;
};

Obstacles remaining(const ClusterContext& ctx, const LocalClusterState& state) noexcept {
    Obstacles result{relocations(ctx, state)};
    for (int i = 0; i < state.enemy_count; ++i) {
        const auto& u = state.enemies[i];
        const int x = u.tile_idx;
        if (!u.alive || x < 0 || x >= state.tile_count || i >= ctx.initial_state.enemy_count ||
            x != ctx.initial_state.enemies[i].tile_idx || !ctx.observed[x]) continue;
        const auto& tile = state.tiles[x];
        if (tile.occupant_side != 2 || tile.occupant_slot != i) continue;
        const auto bit = static_cast<std::uint16_t>(1u << i);
        if (tile.owner_side == 2) result.occupied |= bit;
        if (ctx.screen_range[i] && supply::projects_screen(u.morale, u.fort_cooldown, u.transported))
            result.screens |= bit;
    }
    return result;
}

std::optional<bool> possible(const ClusterContext& ctx, int goal, const Obstacles& flags, const Footprint& footprint) noexcept {
    const auto& b = *ctx.board;
    const auto& grid = b.grid;
    // Every edge costs at least one. A path fitting the largest cap is
    // inside this square, including on wrapped maps. The search detects
    // missing or aliased slots before issuing any exclusion.
    constexpr int width = 2 * sea + 1;
    constexpr int capacity = width * width;
    const auto index = [&](int v) {
        const int x = grid.wrapped_column_delta(goal, v) + sea;
        const int y = v / grid.width - goal / grid.width + sea;
        return x >= 0 && x < width && y >= 0 && y < width ? y * width + x : -1;
    };
    const auto cap = [&](int v) { return b.tiles[v].terrain_id == 1 ? sea : land; };
    const auto source = [&](int v) -> std::optional<int> {
        const auto& t = b.tiles[v];
        // The site and its flag are public. Do not inspect an open-sea
        // flag, unseen disruption or damage. Captures disable the site
        // for this settlement; the current set of potential hubs suffices.
        if (!t.construction || !t.country) return {};
        const int slot = ctx.tile_map.find(v);
        if (!supply::working_hub(t, b.dynamic_battlefield, slot >= 0 && ctx.observed[slot])) return {};
        if (*t.country == ctx.country) return 0;
        if (countries_share_supply_port(b, ctx.country, *t.country)) return 1;
        return {};
    };
    const auto affected = [&](int slot, std::uint16_t mask) {
        if (slot < 0) return false;
        const auto& t = ctx.initial_state.tiles[slot];
        return t.occupant_side == 2 && t.occupant_slot >= 0 &&
               t.occupant_slot < ctx.initial_state.enemy_count && (mask & (1u << t.occupant_slot)) != 0;
    };
    const auto incoming = [&](int v, auto emit) {
        const auto& to = b.tiles[v];
        const int slot = ctx.tile_map.find(v);
        if (affected(slot, flags.occupied) || (slot >= 0 && ctx.observed[slot] && to.fire > 0)) return true;
        // Open-sea flags can identify unseen ships. Land and built
        // sites have public flags. Require passage only if invariant.
        if ((to.terrain_id != 1 || to.construction) && to.country &&
            !countries_can_pass(b, ctx.country, *to.country) && !footprint.may_change(ctx, v)) return true;
        const auto around = grid.neighbors(v);
        bool screened = false;
        if (flags.screens) {
            for (int n : around) {
                if (n >= 0 && (b.tiles[n].terrain_id == 1) == (to.terrain_id == 1) &&
                    affected(ctx.tile_map.find(n), flags.screens)) {
                    screened = true;
                    break;
                }
            }
        }
        // Relax uncertain flags and unmodelled opposition. This graph
        // never authorizes a command or a payment.
        for (int e = 0; e < 6; ++e) {
            const int n = around[e];
            if (n < 0) continue;
            const auto& from = b.tiles[n];
            const int forward = (e + 3) % 6;
            if (!supply::physical_crossing(from, to, forward)) continue;
            if ((from.terrain_id == 1) != (to.terrain_id == 1) &&
                !supply::permits_crossing(b, ctx.country, from, to, forward) &&
                !footprint.may_change(ctx, to.terrain_id == 1 ? v : n)) continue;
            emit(n, supply::step(from, to, forward, screened, false));
        }
        return true;
    };
    return algorithms::has_connection<sea, capacity>(goal, capacity, index, cap, source, incoming);
}
} // namespace

void prepare_opponent_state(const ClusterContext& ctx, const LocalClusterState& first,
                            LocalClusterState& state, SupplyMemo* memo) noexcept {
    // Each sibling starts from its own unprojected ply. The opponent may
    // change the network later but cannot retroactively supply this turn.
    state = first;
    if (!ctx.theater_rollout || !ctx.board || !ctx.board->city_industry) return;
    std::optional<Obstacles> mask;
    std::optional<Footprint> footprint;
    for (int i = 0; i < state.friendly_count; ++i) {
        auto& u = state.friendlies[i];
        if (!u.alive || u.tile_idx < 0 || u.tile_idx >= state.tile_count ||
            u.isolated_reset < 0 || u.max_movement == u.isolated_reset) continue;
        if (!mask) mask = remaining(ctx, state);
        const auto& flags = *mask;
        const int slot = u.tile_idx;
        const int target = state.tiles[slot].world_tile;
        if (target < 0 || target >= ctx.board->grid.tile_count() || ctx.tile_map.find(target) != slot) continue;
        auto* stored = memo ? &memo->at[slot] : nullptr;
        std::optional<bool> path;
        if (stored && stored->occupied == flags.occupied && stored->screens == flags.screens &&
            stored->moves == flags.moves)
            path = stored->possible;
        if (!path) {
            if (!footprint) footprint.emplace(ctx, flags.moves);
            path = possible(ctx, target, flags, *footprint);
            if (stored) *stored = {flags.occupied, flags.screens, flags.moves, path};
        }
        // Only a complete negative certificate changes the existing
        // conditional reset. No supply credit, age or action is committed.
        if (path && !*path) u.max_movement = u.isolated_reset;
    }
}
} // namespace ew4::rules::oep_detail
