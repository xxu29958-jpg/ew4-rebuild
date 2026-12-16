#include "rules/ai_oep_internal.hpp"
#include "rules/combat_factors.hpp"
#include "rules/decision_observer.hpp"
#include "rules/damage_formula.hpp"
#include "algorithms/cover.hpp"

#include <algorithm>
#include <cmath>

namespace ew4::rules::oep_detail {
namespace {
namespace coverage = algorithms::cover;

int optimistic_damage(const SimUnit& src, const SimUnit& dst, const SimTile& site) noexcept {
    // Only upper-bound the stationary defender and one directed hit in
    // this local ply. No actor recovers strength between peer actions.
    if (src.grade < 0 || src.grade > 2 || dst.grade < 0 || dst.grade > 2 ||
        src.strength < 0 || dst.strength <= 0 || src.min_attack < 0 || src.max_attack < 0 ||
        static_cast<unsigned>(dst.category) > 4u) return -1;
    const int rolls = sim_damage_roll_count(src);
    const int opposing = sim_damage_roll_count(dst);
    const damage_detail::Modifiers attack{1, std::max(0, int(src.cmd_cat_ability)), 0,
                                           src.equip_attack, 0, 0, 0};
    const damage_detail::Modifiers defense{-3, 0, dst.veteran_level, 0, dst.equip_defense, 0, 0};
    const int maximum = std::max(src.min_attack, src.max_attack);
    const float raw = static_cast<float>(rolls * maximum) +
        static_cast<float>(attack.attack(rolls) - defense.defense(opposing));
    // Land and cover at the firing point can only help. Ignore all
    // nonnegative reductions, including probabilistic avoidance.
    const auto factor = damage_detail::direction_factor(
        {src.category, std::clamp<int>(src.weapon, 0, 5), src.army_type, src.equipment,
         src.has_skill_17_or_item12, src.has_skill_4},
        {dst.category, dst.equipment, dst.has_skill_16},
        {0, false, true}, {site.construction_type, site.terrain_id == 1, site.vegetation > 0}, false);
    return std::max(1, static_cast<int>(std::ceil(damage_detail::scale(raw, factor, 0.0f))));
}

} // namespace

// In a valid first-ply permutation every peer has one primary action.
// This proves only impossibility in the represented menu. Do not apply the
// inference to a later replan, a live order, or an unseen participant.
bool impossible_entry(const ClusterContext& ctx, int mover, const OepAction& action) noexcept {
    static_assert(kMaxClusterFriendly <= 8);
    std::array<coverage::Source, kMaxClusterFriendly - 1> peers{};
    coverage::Amount need{};
    int count = 0;
    const auto& st = ctx.initial_state;
    if (!ctx.theater_rollout || ctx.support.any || action.kind != OepActionKind::move_only ||
        !action.requires_vacant_landing || action.surge_entry || action.landing_idx < 0 ||
        action.landing_idx == action.via_tile_idx || mover < 0 || mover >= st.friendly_count ||
        st.friendly_count > kMaxClusterFriendly) return false;
    const std::array<int, 2> target{action.landing_idx, action.via_tile_idx};
    const int dims = target[1] < 0 ? 1 : 2;
    for (int i = 0; i < dims; ++i) {
        if (target[i] >= st.tile_count) return false;
        const auto& t = st.tiles[target[i]];
        if (t.occupant_side != 2 || t.occupant_slot < 0 || t.occupant_slot >= st.enemy_count) return false;
        const auto& u = st.enemies[t.occupant_slot];
        if (!u.alive || u.strength <= 0 || u.tile_idx != target[i]) return false;
        need[i] = u.strength;
    }
    for (int f = 0; f < st.friendly_count; ++f) {
        if (f == mover) continue;
        const auto& u = st.friendlies[f];
        if (u.army_type == 13) return false; // Splash can affect an unlisted target.
        std::array<bool, 2> direct{}, follow{};
        for (int j = 1; j < ctx.action_counts[f]; ++j) {
            const auto& a = ctx.actions[f][j];
            if (a.kind == OepActionKind::attack_only || a.kind == OepActionKind::move_attack)
                for (int i = 0; i < dims; ++i) direct[i] |= a.target_idx == target[i];
        }
        if (u.category == ArmyCategory::cavalry) {
            for (int j = 1; j < ctx.blitz_counts[f]; ++j) {
                const auto& b = ctx.blitz_options[f][j];
                if (b.kind == OepActionKind::attack_only)
                    for (int i = 0; i < dims; ++i) follow[i] |= b.dest_idx == target[i];
            }
        }
        auto& offer = peers[count++];
        for (int i = 0; i < dims; ++i) {
            if (!direct[i] && !follow[i]) continue;
            const auto& t = st.tiles[target[i]];
            const int cap = optimistic_damage(u, st.enemies[t.occupant_slot], t);
            if (cap < 0) return false;
            offer[i][i] = cap;
            // A second strike follows a kill. It may hit the other
            // defender but cannot hit the same living defender twice.
            if (follow[i]) offer[1 - i][i] = cap;
        }
    }
    const auto result = coverage::evaluate(std::span(peers).first(static_cast<std::size_t>(count)), need);
    return result.answer == coverage::Answer::insufficient;
}

namespace {
struct VacantOption {
    int actor, index;
    OepAction action;
    OepGenome proposal{};
};

// Each invalid entry may release at most one distinct vacant landing, in
// the same order as the ordinary move fillers. The old menu is immutable
// during generation, selection, repair and all ordinary reply requests.
class VacantOptions {
    const ClusterContext& ctx;
    std::span<const std::uint8_t> visible;
    int actor = 0, index = 1;
    std::size_t from = 0;
public:
    VacantOptions(const ClusterContext& c, std::span<const std::uint8_t> v) : ctx(c), visible(v) {}

    std::optional<VacantOption> next() {
        const auto& st = ctx.initial_state;
        for (; actor < st.friendly_count; ++actor, index = 1, from = 0) {
            if (ctx.friendly_tiers[actor] != UnitAbstractionTier::pivotal ||
                ctx.action_counts[actor] != kMaxUnitActions || !ctx.friendly_can_move[actor]) continue;
            const auto& menu = ctx.actions[actor];
            const auto& vacant = ctx.legal_vacant_world_landings[actor];
            while (index < kMaxUnitActions && from < vacant.size()) {
                const int slot = index++;
                const auto& action = menu[slot];
                if (!action.is_objective_capture || !action.requires_vacant_landing || action.surge_entry ||
                    action.kind != OepActionKind::move_only || action.landing_idx < 0 ||
                    action.landing_idx >= st.tile_count || action.is_city_relief || action.is_retreat ||
                    action.creates_pincer || action.is_amphibious_stage || action.is_standoff_screen ||
                    action.landing_idx == ctx.objective_idx ||
                    st.tiles[action.landing_idx].world_tile == ctx.directive_target ||
                    !impossible_entry(ctx, actor, action)) continue;
                while (from < vacant.size()) {
                    const auto tile = ctx.tile_map.find(vacant[from++]);
                    if (tile < 0 || st.tiles[tile].occupant_side || st.tiles[tile].fire > 0) continue;
                    if (std::any_of(menu.begin(), menu.end(), [&](const OepAction& a) {
                        return a.kind == OepActionKind::move_only && a.landing_idx == tile;
                    })) continue;
                    OepAction move{OepActionKind::move_only, tile};
                    move.is_filler = true;
                    if (action_to_live_plan(ctx, *ctx.board, *ctx.defs, ctx.country, visible, actor, move))
                        return VacantOption{actor, slot, move};
                }
            }
        }
        return {};
    }
};
} // namespace

bool review_vacant_moves(ClusterContext& ctx, std::span<const std::uint8_t> visible,
                         unsigned saved_first, unsigned saved_extensions, OepGenome& incumbent,
                         LocalClusterState& scratch, OepClusterDiagnostics* diagnostics) {
    if (!saved_first || !saved_extensions || !ctx.theater_rollout || ctx.surge.entry_action >= 0 ||
        !ctx.board || !ctx.defs || ctx.support.any) return false;
    VacantOptions options(ctx, visible);
    const auto rate = [&](VacantOption& trial) -> std::optional<std::int64_t> {
        auto& g = trial.proposal;
        const int f = trial.actor;
        g = incumbent;
        g.action_idx[f] = static_cast<std::int8_t>(trial.index);
        g.blitz_idx[f] = 0;
        g.signature = compute_genome_signature(g, ctx.initial_state.friendly_count);
        auto& entry = ctx.actions[f][trial.index];
        const auto saved = entry;
        entry = trial.action;
        g.ply1_score = simulate_ply1_genome(ctx, g, scratch).score;
        entry = saved;
        if (diagnostics) ++diagnostics->total_ply1_evals;
        note_operator(ctx.country, "oep_vacant_checked");
        if (scratch.friendlies[f].tile_idx != trial.action.landing_idx) return {};
        // A changed menu cannot read the old cache. This evaluation consumes
        // a saved extension only once, even when no further ply is available.
        evaluate_flexible_horizon(ctx, g, scratch, true, diagnostics);
        note_operator(ctx.country, "oep_vacant_extended");
        return g.rank_key;
    };
    const auto best = search::review_spares<VacantOption>(
        saved_first, saved_extensions, incumbent.rank_key, [&] { return options.next(); }, rate);
    if (!best) return false;
    ctx.actions[best->actor][best->index] = best->action;
    incumbent = best->proposal;
    note_operator(ctx.country, "oep_vacant_selected");
    return true;
}

} // namespace ew4::rules::oep_detail
