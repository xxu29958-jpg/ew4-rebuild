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
struct Obstacles {
    std::uint16_t occupied = 0, screens = 0;
};

Obstacles remaining(const ClusterContext& ctx, const LocalClusterState& state) noexcept {
    Obstacles result;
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

std::optional<bool> possible(const ClusterContext& ctx, int goal, Obstacles flags) noexcept {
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
        // An intermediate move can transfer surrounding land, not just
        // the destination. Relax passage, dock rights and unmodelled
        // opposition. This graph never authorizes a command or a payment.
        for (int e = 0; e < 6; ++e) {
            const int n = around[e];
            if (n < 0) continue;
            const auto& from = b.tiles[n];
            const int forward = (e + 3) % 6;
            if (supply::physical_crossing(from, to, forward))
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
    for (int i = 0; i < state.friendly_count; ++i) {
        auto& u = state.friendlies[i];
        if (!u.alive || u.tile_idx < 0 || u.tile_idx >= state.tile_count ||
            u.isolated_reset < 0 || u.max_movement == u.isolated_reset) continue;
        if (!mask) mask = remaining(ctx, state);
        const auto flags = *mask;
        const int slot = u.tile_idx;
        const int target = state.tiles[slot].world_tile;
        if (target < 0 || target >= ctx.board->grid.tile_count() || ctx.tile_map.find(target) != slot) continue;
        auto* stored = memo ? &memo->at[slot] : nullptr;
        std::optional<bool> path;
        if (stored && stored->occupied == flags.occupied && stored->screens == flags.screens)
            path = stored->possible;
        if (!path) {
            path = possible(ctx, target, flags);
            if (stored) *stored = {flags.occupied, flags.screens, path};
        }
        // Only a complete negative certificate changes the existing
        // conditional reset. No supply credit, age or action is committed.
        if (path && !*path) u.max_movement = u.isolated_reset;
    }
}
} // namespace ew4::rules::oep_detail
