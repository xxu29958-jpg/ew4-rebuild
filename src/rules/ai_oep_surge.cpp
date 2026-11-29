#include "rules/ai_oep_internal.hpp"
#include "rules/theater_surge_entry.hpp"

namespace ew4::rules::oep_detail {
namespace {
int cluster_slot(const ClusterContext& ctx, const CombatSnapshot& board, std::uint64_t id) {
    for (int u = 0; id && u < ctx.initial_state.friendly_count; ++u)
        if (board.tiles[ctx.friendly_world_tiles[u]].unit->identity == id) return u;
    return -1;
}
}
void prepare_surge_seed(ClusterContext& ctx, const CombatSnapshot& board, const CombatDefinitions& defs, int round,
                        const FrontOrder* order, std::span<const std::uint8_t> vis, const OepClusterConfig& cfg) {
    if (!order || cfg.population_size <= 8) return;
    SurgeBoard view{board, defs, ctx.country, round, vis};
    auto binding = selected_surge(view);
    if (!binding || binding->sector != order->sector || binding->target != order->target) return;
    const auto& i = *binding;
    const int t = ctx.tile_map.find(i.target), a = ctx.tile_map.find(i.approach);
    const int v = cluster_slot(ctx, board, i.vanguard), e = cluster_slot(ctx, board, i.reserve);
    const int p = cluster_slot(ctx, board, i.prep);
    if (t < 0 || a < 0 || v < 0 || e < 0 || (i.prep && p < 0)) return;
    const int cap = std::clamp(ctx.friendly_tiers[e] == UnitAbstractionTier::pivotal ?
        cfg.max_pivotal_actions : cfg.max_active_actions, 1, kMaxUnitActions);
    if (ctx.action_counts[e] >= cap) return;
    int prep_action = -1;
    if (p >= 0) {
        for (int n = 1; n < ctx.action_counts[p]; ++n) {
            const auto& act = ctx.actions[p][n];
            if (act.kind == OepActionKind::attack_only && act.target_idx == t) { prep_action = n; break; }
        }
        if (prep_action < 0) return;
    }
    const auto& st = ctx.initial_state;
    for (int n = 1; n < ctx.action_counts[v]; ++n) {
        const auto& act = ctx.actions[v][n];
        if (act.target_idx != t) continue;
        int b = act.landing_idx, landing = t, blitz = 0;
        if (act.kind == OepActionKind::attack_only && st.friendlies[v].category == ArmyCategory::cavalry) {
            for (int k = 1; k < ctx.blitz_counts[v]; ++k)
                if (ctx.blitz_options[v][k].kind == OepActionKind::move_only && ctx.blitz_options[v][k].dest_idx == t)
                    blitz = k;
            if (!blitz) continue;
            b = t;
            landing = a;
        } else if (act.kind != OepActionKind::move_attack || b < 0) continue;
        auto proof = can_complete_second_echelon_entry(ForecastEntry{view, st.tiles[b].world_tile}, i,
                                                       st.tiles[landing].world_tile);
        if (!proof || proof.path.size() > kMaxClusterTiles) continue;
        ClusterContext::SurgeSeed seed;
        seed.prep = p; seed.vanguard = v; seed.reserve = e;
        seed.prep_action = prep_action; seed.attack_action = n; seed.blitz = blitz;
        seed.target = t; seed.approach = a; seed.vanguard_end = b;
        const auto& unit = *board.tiles[proof.source].unit;
        seed.budget = unit.movement;
        bool complete = true;
        for (int world : proof.path) {
            const auto local = ctx.tile_map.find(world);
            if (local < 0) { complete = false; break; }
            const int k = seed.path_size++;
            seed.path[k] = local;
            if (k == 0) continue;
            const auto& tile = st.tiles[local];
            const auto preceding = std::ranges::find(tile.nbr, seed.path[k-1]);
            if (preceding == tile.nbr.end()) { complete = false; break; }
            const int entry = static_cast<int>(preceding - tile.nbr.begin());
            const auto& mover = st.friendlies[e];
            const int raw = movement_entry_cost(board, defs, world, entry, mover.category, false, mover.geography,
                                                 {ctx.country, false, -1, vis});
            if (raw < 0) { complete = false; break; }
            seed.cost[k] = ((tile.river_edges & ~tile.bridge_edges) & (1U << entry)) ? seed.budget : raw;
        }
        if (!complete) continue;
        OepAction move;
        move.kind = OepActionKind::move_only;
        move.landing_idx = static_cast<std::int8_t>(landing);
        move.surge_entry = true;
        move.requires_vacant_landing = true;
        move.is_objective_capture = landing == t;
        seed.entry_action = ctx.action_counts[e]++;
        ctx.actions[e][seed.entry_action] = move;
        ctx.surge = seed;
        return;
    }
}

bool make_surge_seed(const ClusterContext& ctx, OepGenome& genome) noexcept {
    const auto& s = ctx.surge;
    if (s.entry_action < 0) return false;
    int n = 0;
    if (s.prep >= 0) {
        genome.order[n++] = static_cast<std::int8_t>(s.prep);
        genome.action_idx[s.prep] = static_cast<std::int8_t>(s.prep_action);
    }
    genome.order[n++] = static_cast<std::int8_t>(s.vanguard);
    genome.order[n++] = static_cast<std::int8_t>(s.reserve);
    genome.action_idx[s.vanguard] = static_cast<std::int8_t>(s.attack_action);
    genome.blitz_idx[s.vanguard] = static_cast<std::int8_t>(s.blitz);
    genome.action_idx[s.reserve] = static_cast<std::int8_t>(s.entry_action);
    for (int u = 0; u < ctx.initial_state.friendly_count; ++u)
        if (u != s.prep && u != s.vanguard && u != s.reserve) genome.order[n++] = static_cast<std::int8_t>(u);
    genome.signature = compute_genome_signature(genome, n);
    return true;
}

bool surge_path_open(const ClusterContext& ctx, const LocalClusterState& st) noexcept {
    const auto& s = ctx.surge;
    if (s.path_size < 2 || !st.friendlies[s.reserve].alive || !st.friendlies[s.vanguard].alive ||
        st.friendlies[s.vanguard].tile_idx != s.vanguard_end || st.friendlies[s.reserve].tile_idx != s.path[0] ||
        st.tiles[s.approach].occupant_side || st.tiles[s.path[s.path_size-1]].occupant_side ||
        st.tiles[s.target].occupant_side == 2) return false;
    int remaining = s.budget;
    for (int k = 1; k < s.path_size; ++k) {
        if (st.tiles[s.path[k]].occupant_side == 2 ||
            (s.cost[k] > remaining && (k != 1 || remaining <= 0))) return false;
        remaining -= s.cost[k];
    }
    return true;
}
} // namespace ew4::rules::oep_detail
