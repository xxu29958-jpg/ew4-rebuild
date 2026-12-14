#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_targets.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_surge_entry.hpp"

#include <algorithm>

namespace ew4::rules::oep_detail {
namespace {
int cluster_slot(const ClusterContext& ctx, const CombatSnapshot& board, std::uint64_t id) {
    for (int u = 0; id && u < ctx.initial_state.friendly_count; ++u)
        if (board.tiles[ctx.friendly_world_tiles[u]].unit->identity == id) return u;
    return -1;
}

int unit_action_cap(const ClusterContext& ctx, const OepClusterConfig& cfg, int u_slot) {
    return std::clamp(ctx.friendly_tiers[static_cast<std::size_t>(u_slot)] == UnitAbstractionTier::pivotal
                          ? cfg.max_pivotal_actions
                          : cfg.max_active_actions,
                      1, kMaxUnitActions);
}

// Plan edits without changing the table used by ordinary genomes. A matching
// action keeps its original flags and prior. Only unassigned fillers are spare.
struct ActionSlot {
    int index = -1;
    bool insert = false;

    void commit(ClusterContext& ctx, int actor, const OepAction& action) const {
        if (!insert) return;
        ctx.actions[actor][index] = action;
        if (ctx.action_counts[actor] == index) ++ctx.action_counts[actor];
    }
};

ActionSlot available_action(const ClusterContext& ctx, int u_slot, int cap, const OepAction& cand) {
    const auto& arr = ctx.actions[static_cast<std::size_t>(u_slot)];
    const int cnt = ctx.action_counts[static_cast<std::size_t>(u_slot)];
    for (int k = 1; k < cnt; ++k) {
        const auto& ex = arr[static_cast<std::size_t>(k)];
        if (ex.kind == cand.kind && ex.landing_idx == cand.landing_idx && ex.target_idx == cand.target_idx &&
            ex.surge_entry == cand.surge_entry) {
            return {k, false};
        }
    }
    if (cnt < cap) return {cnt, true};
    for (int k = cnt - 1; k >= 1; --k) {
        const auto& ex = arr[static_cast<std::size_t>(k)];
        if (ex.is_filler && !ex.is_city_relief && !ex.is_objective_capture && !ex.surge_entry)
            return {k, true};
    }
    return {};
}

int available_blitz(const ClusterContext& ctx, int v_slot, std::int8_t target_local) {
    const auto& arr = ctx.blitz_options[static_cast<std::size_t>(v_slot)];
    const int cnt = ctx.blitz_counts[static_cast<std::size_t>(v_slot)];
    for (int k = 1; k < cnt; ++k) {
        if (arr[static_cast<std::size_t>(k)].kind == OepActionKind::move_only &&
            arr[static_cast<std::size_t>(k)].dest_idx == target_local) {
            return k;
        }
    }
    return cnt < kMaxBlitzOptions ? cnt : 0;
}
} // namespace

void prepare_surge_seed(ClusterContext& ctx, const CombatSnapshot& board, const CombatDefinitions& defs, int round,
                        const FrontOrder* order, std::span<const std::uint8_t> vis, const OepClusterConfig& cfg) {
    if (!order || cfg.population_size <= 8) return;
    SurgeBoard view{board, defs, ctx.country, round, vis};
    auto binding = selected_surge(view);
    if (!binding || binding->sector != order->sector || binding->target != order->target) return;
    const auto& i = *binding;

    // Revalidate live visible state before attempting to seed OEP (no impossible actions on changed state).
    const int v_world = surge_role_tile(view, i.vanguard);
    const int e_world = surge_role_tile(view, i.reserve);
    if (i.target < 0 || static_cast<std::size_t>(i.target) >= vis.size() || !vis[static_cast<std::size_t>(i.target)] ||
        !board.tiles[static_cast<std::size_t>(i.target)].unit ||
        !tile_hostile_to(board, ctx.country, board.tiles[static_cast<std::size_t>(i.target)]) ||
        v_world < 0 || e_world < 0 || v_world != i.approach ||
        board.tiles[static_cast<std::size_t>(v_world)].unit->attack_blocked ||
        board.tiles[static_cast<std::size_t>(v_world)].unit->movement <= 0 ||
        board.tiles[static_cast<std::size_t>(e_world)].unit->movement <= 0) {
        note_operator(ctx.country, "u_seed_skip_state_changed");
        return;
    }

    // If a three-role surge's artillery `prep` has already fired this round (leaving defender weakened
    // and alive), continue cleanly with the remaining (vanguard -> reserve) sequence instead of failing `p < 0`.
    bool prep_pending = false;
    int p_world = -1;
    if (i.prep) {
        p_world = surge_role_tile(view, i.prep);
        if (p_world < 0 || board.tiles[static_cast<std::size_t>(p_world)].unit->strength <= 0 ||
            board.tiles[static_cast<std::size_t>(p_world)].unit->morale == -3) {
            note_operator(ctx.country, "u_seed_skip_state_changed");
            return;
        }
        const auto& pu = *board.tiles[static_cast<std::size_t>(p_world)].unit;
        if (!pu.attack_blocked && pu.fort_cooldown <= 0 && pu.behavior >= 0 && pu.behavior <= 3 &&
            attack_range_allows(board, defs, p_world, p_world, i.target)) {
            prep_pending = true;
        }
    }
    SurgeIntent forecast_intent = i;
    if (!prep_pending) forecast_intent.prep = 0;

    const int t = ctx.tile_map.find(i.target), a = ctx.tile_map.find(i.approach);
    const int v = cluster_slot(ctx, board, i.vanguard), e = cluster_slot(ctx, board, i.reserve);
    const int p = prep_pending ? cluster_slot(ctx, board, i.prep) : -1;
    const auto& st = ctx.initial_state;
    if (t < 0 || a < 0 || v < 0 || e < 0 || (prep_pending && p < 0) ||
        st.tiles[static_cast<std::size_t>(t)].occupant_side != 2) {
        if (t >= 0 || v >= 0 || e >= 0 || p >= 0) {
            note_operator(ctx.country, "u_seed_skip_cluster");
        }
        return;
    }

    const std::int8_t enemy_slot = st.tiles[static_cast<std::size_t>(t)].occupant_slot;
    const int e_cap = unit_action_cap(ctx, cfg, e);
    const int v_cap = unit_action_cap(ctx, cfg, v);
    if (e_cap <= 1 || v_cap <= 1) {
        note_operator(ctx.country, "u_seed_skip_no_slot");
        return;
    }

    ActionSlot prep_slot;
    OepAction prep_shot{};
    if (p >= 0) {
        if (!ctx.friendly_can_attack[p]) {
            note_operator(ctx.country, "u_seed_skip_no_opening");
            return;
        }
        prep_shot.kind = OepActionKind::attack_only;
        prep_shot.landing_idx = st.friendlies[p].tile_idx;
        prep_shot.target_idx = static_cast<std::int8_t>(t);
        prep_shot.target_enemy_slot = enemy_slot;
        prep_slot = available_action(ctx, p, unit_action_cap(ctx, cfg, p), prep_shot);
        if (prep_slot.index < 1) {
            note_operator(ctx.country, "u_seed_skip_no_slot");
            return;
        }
    }

    bool no_slot = false;
    auto commit_seed_if_valid = [&](ActionSlot attack, const OepAction& shot, int b_local, int landing_local,
                                    int blitz_idx) -> bool {
        if (attack.index < 1 || (b_local == t && !blitz_idx)) {
            no_slot = true;
            return false;
        }
        auto proof = can_complete_second_echelon_entry(
            ForecastEntry{view, st.tiles[static_cast<std::size_t>(b_local)].world_tile}, forecast_intent,
            st.tiles[static_cast<std::size_t>(landing_local)].world_tile);
        if (!proof || proof.path.size() > kMaxClusterTiles) return false;
        ClusterContext::SurgeSeed seed;
        seed.prep = p;
        seed.vanguard = v;
        seed.reserve = e;
        seed.prep_action = prep_slot.index;
        seed.attack_action = attack.index;
        seed.blitz = blitz_idx;
        seed.target = t;
        seed.approach = a;
        seed.vanguard_end = b_local;
        const auto& unit = *board.tiles[static_cast<std::size_t>(proof.source)].unit;
        seed.budget = unit.movement;
        bool complete = true;
        for (int world : proof.path) {
            const auto local = ctx.tile_map.find(world);
            if (local < 0) { complete = false; break; }
            const int k = seed.path_size++;
            seed.path[static_cast<std::size_t>(k)] = local;
            if (k == 0) continue;
            const auto& tile = st.tiles[static_cast<std::size_t>(local)];
            const auto preceding = std::ranges::find(tile.nbr, seed.path[static_cast<std::size_t>(k - 1)]);
            if (preceding == tile.nbr.end()) { complete = false; break; }
            const int entry = static_cast<int>(preceding - tile.nbr.begin());
            const auto& mover = st.friendlies[static_cast<std::size_t>(e)];
            const int raw = movement_entry_cost(board, defs, world, entry, mover.category, false, mover.geography,
                                                {ctx.country, false, -1, vis});
            if (raw < 0) { complete = false; break; }
            seed.cost[static_cast<std::size_t>(k)] =
                ((tile.river_edges & ~tile.bridge_edges) & (1U << entry)) ? seed.budget : raw;
        }
        if (!complete) return false;
        OepAction move{};
        move.kind = OepActionKind::move_only;
        move.landing_idx = static_cast<std::int8_t>(landing_local);
        move.surge_entry = true;
        move.requires_vacant_landing = true;
        move.is_objective_capture = (landing_local == t);
        const auto entry_slot = available_action(ctx, e, e_cap, move);
        if (entry_slot.index < 1) {
            no_slot = true;
            return false;
        }
        // The path proof requires distinct actors. Apply their edits together
        // only after all prerequisites and the last slot have been checked.
        if (p >= 0) prep_slot.commit(ctx, p, prep_shot);
        attack.commit(ctx, v, shot);
        if (blitz_idx > 0 && blitz_idx == ctx.blitz_counts[v]) {
            ctx.blitz_options[v][blitz_idx] = {OepActionKind::move_only, static_cast<std::int8_t>(t), -1};
            ++ctx.blitz_counts[v];
        }
        entry_slot.commit(ctx, e, move);
        seed.entry_action = entry_slot.index;
        ctx.surge = seed;
        return true;
    };

    // Pass 1: match existing actions already present in vanguard's portfolio (preserves canonical action order).
    for (int n = 1; n < ctx.action_counts[static_cast<std::size_t>(v)]; ++n) {
        const auto& act = ctx.actions[static_cast<std::size_t>(v)][static_cast<std::size_t>(n)];
        if (act.target_idx != t) continue;
        int b = act.landing_idx, landing = t, blitz = 0;
        if (act.kind == OepActionKind::attack_only && st.friendlies[static_cast<std::size_t>(v)].category == ArmyCategory::cavalry) {
            for (int k = 1; k < ctx.blitz_counts[static_cast<std::size_t>(v)]; ++k)
                if (ctx.blitz_options[static_cast<std::size_t>(v)][static_cast<std::size_t>(k)].kind == OepActionKind::move_only &&
                    ctx.blitz_options[static_cast<std::size_t>(v)][static_cast<std::size_t>(k)].dest_idx == t)
                    blitz = k;
            if (!blitz) continue;
            b = t;
            landing = a;
        } else if (act.kind != OepActionKind::move_attack || b < 0) {
            continue;
        }
        if (commit_seed_if_valid({n, false}, act, b, landing, blitz)) return;
    }

    // Pass 2: fog-legal parity fallback when vanguard's move_attack or cavalry blitz was pruned out of its
    // compact action budget (e.g., Active 4-action tier preferring stationary attack_only).
    if (ctx.friendly_can_attack[static_cast<std::size_t>(v)]) {
        if (st.friendlies[static_cast<std::size_t>(v)].category == ArmyCategory::cavalry &&
            attack_range_allows(board, defs, v_world, v_world, i.target)) {
            OepAction atk{};
            atk.kind = OepActionKind::attack_only;
            atk.landing_idx = st.friendlies[static_cast<std::size_t>(v)].tile_idx;
            atk.target_idx = static_cast<std::int8_t>(t);
            atk.target_enemy_slot = enemy_slot;
            const auto v_slot = available_action(ctx, v, v_cap, atk);
            const int blitz = available_blitz(ctx, v, static_cast<std::int8_t>(t));
            if (commit_seed_if_valid(v_slot, atk, t, a, blitz)) return;
        }
        if (ctx.friendly_can_move[static_cast<std::size_t>(v)]) {
            const auto& vacant = ctx.legal_vacant_world_landings[static_cast<std::size_t>(v)];
            for (int b_world : board.grid.neighbors(i.target)) {
                if (b_world < 0 || b_world == v_world ||
                    static_cast<std::size_t>(b_world) >= vis.size() || !vis[static_cast<std::size_t>(b_world)] ||
                    board.tiles[static_cast<std::size_t>(b_world)].unit ||
                    board.tiles[static_cast<std::size_t>(b_world)].terrain_id == 1) {
                    continue;
                }
                if (std::ranges::find(vacant, b_world) == vacant.end()) continue;
                if (!attack_range_allows(board, defs, v_world, b_world, i.target)) continue;
                const int b_local = ctx.tile_map.find(b_world);
                if (b_local < 0) continue;
                OepAction ma{};
                ma.kind = OepActionKind::move_attack;
                ma.landing_idx = static_cast<std::int8_t>(b_local);
                ma.target_idx = static_cast<std::int8_t>(t);
                ma.target_enemy_slot = enemy_slot;
                const auto v_slot = available_action(ctx, v, v_cap, ma);
                if (commit_seed_if_valid(v_slot, ma, b_local, t, 0)) return;
            }
        }
    }

    note_operator(ctx.country, no_slot ? "u_seed_skip_no_slot" : "u_seed_skip_no_opening");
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

int place_surge_seed(const ClusterContext& ctx, std::span<OepGenome> population) noexcept {
    constexpr std::size_t first_diverse = 8;
    if (population.size() <= first_diverse) return -1;

    // Keep the same ordinary sample for all unrelated roles. Choose where
    // to store the proposal only after seeing the full initial population.
    auto proposal = population[first_diverse];
    if (!make_surge_seed(ctx, proposal)) return -1;
    const auto wanted = evaluation_key(ctx, proposal, OepIdentity::genome);
    std::size_t replace = population.size();
    for (std::size_t i = 0; i < population.size(); ++i) {
        const auto key = evaluation_key(ctx, population[i], OepIdentity::genome);
        if (key == wanted) return static_cast<int>(i);
        if (i < first_diverse || replace < population.size()) continue;
        // Exact identity includes wait positions, order and blitz choices.
        // Prefer a spare diversity slot before compacting opening profiles.
        for (std::size_t j = 0; j < i; ++j) {
            if (evaluation_key(ctx, population[j], OepIdentity::genome) == key) {
                replace = i;
                break;
            }
        }
    }
    // Keep greedy (0), hold (6), and siege hold (7) in place. If two
    // opening profiles are identical, one copy can carry the displaced
    // diversity sample. The new proposal still uses only a diversity slot.
    if (replace == population.size()) {
        replace = first_diverse;
        for (std::size_t i = 1; i <= 5; ++i) {
            const auto key = evaluation_key(ctx, population[i], OepIdentity::genome);
            const auto opening = population.first(first_diverse);
            if (std::any_of(opening.begin(), opening.end(), [&](const OepGenome& other) {
                    return &other != &population[i] && evaluation_key(ctx, other, OepIdentity::genome) == key;
                })) {
                population[i] = population[first_diverse];
                break;
            }
        }
    }
    population[replace] = proposal;
    return static_cast<int>(replace);
}

// A selected sequence describes the plan only. Actual entry still needs the
// settlement witness. Other formations may act between the bound roles.
bool retains_surge_sequence(const ClusterContext& ctx, const OepGenome& genome) noexcept {
    const auto& s = ctx.surge;
    const int count = ctx.initial_state.friendly_count;
    if (s.entry_action < 0 || s.reserve < 0 || s.reserve >= count || s.vanguard < 0 || s.vanguard >= count ||
        s.prep >= count || genome.action_idx[s.reserve] != s.entry_action ||
        genome.action_idx[s.vanguard] != s.attack_action ||
        (s.blitz && genome.blitz_idx[s.vanguard] != s.blitz) ||
        (s.prep >= 0 && genome.action_idx[s.prep] != s.prep_action)) return false;
    bool prepared = s.prep < 0;
    bool struck = false;
    for (int n = 0; n < count; ++n) {
        const int slot = genome.order[n];
        if (slot == s.prep) prepared = true;
        if (slot == s.vanguard) struck = prepared;
        if (slot == s.reserve) return struck;
    }
    return false;
}

bool surge_path_open(const ClusterContext& ctx, const LocalClusterState& st) noexcept {
    const auto& s = ctx.surge;
    auto fit = [&](int role) { return st.friendlies[role].alive && st.friendlies[role].morale != -3; };
    if (s.path_size < 2 || !fit(s.reserve) || !fit(s.vanguard) || (s.prep >= 0 && !fit(s.prep)) ||
        st.friendlies[s.reserve].movement <= 0 || st.friendlies[s.reserve].tile_idx != s.path[0] ||
        st.friendlies[s.vanguard].tile_idx != s.vanguard_end || st.tiles[s.approach].occupant_side ||
        st.tiles[s.path[s.path_size-1]].occupant_side) return false;
    const auto& target = st.tiles[s.target];
    if (s.path[s.path_size-1] == s.target) {
        if (target.owner_side != 2) return false;
    } else if (target.owner_side != 1 || target.occupant_side != 1 || target.occupant_slot != s.vanguard) {
        return false;
    }
    int remaining = s.budget;
    for (int k = 1; k < s.path_size; ++k) {
        if (st.tiles[s.path[k]].occupant_side == 2 ||
            (s.cost[k] > remaining && (k != 1 || remaining <= 0))) return false;
        remaining -= s.cost[k];
    }
    return true;
}
} // namespace ew4::rules::oep_detail
