#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/unit_turn.hpp"

#include <cmath>

namespace ew4::rules::oep_detail {
namespace {
// Each vertex belongs to at most one bucket. Distances can only decrease before extraction.
struct DialBuckets {
    std::array<int, 29> head{};
    std::array<int, kMaxClusterTiles> prev{}, next{};
    int size = 0;
    DialBuckets() { head.fill(-1); }
    void erase(int tile, int distance) noexcept {
        if (prev[tile] >= 0) next[prev[tile]] = next[tile];
        else head[distance % 29] = next[tile];
        if (next[tile] >= 0) prev[next[tile]] = prev[tile];
        --size;
    }
    void insert(int tile, int distance) noexcept {
        auto& first = head[distance % 29];
        prev[tile] = -1;
        next[tile] = first;
        if (first >= 0) prev[first] = tile;
        first = tile;
        ++size;
    }
};

bool mobile_land(const ClusterContext& ctx, int slot) {
    const auto& u = ctx.initial_state.friendlies[slot];
    return u.alive && ctx.friendly_can_move[slot] && !u.is_garrison_reserved && !u.transported &&
           u.category != ArmyCategory::fort && u.category != ArmyCategory::navy;
}
}

int wavefront_lambda(float defense) noexcept {
    if (!std::isfinite(defense) || defense <= 0) return 0;
    return static_cast<int>(std::min(8.0, 6.0 * static_cast<double>(defense)));
}

void reverse_wavefront(const LocalClusterState& state, const WaveEdges& incoming, int target,
                       RootPotential& field) noexcept {
    if (state.tile_count > kMaxClusterTiles || target < 0 || target >= state.tile_count) return;
    field.nodes[target].distance = 0;
    DialBuckets queue;
    queue.insert(target, 0);
    for (int distance = 0; queue.size; ++distance) {
        auto& head = queue.head[distance % 29];
        while (head >= 0) {
            const int y = head;
            queue.erase(y, distance);
            const auto& end = field.nodes[y];
            field.potential[y] = static_cast<std::uint16_t>(std::max(0, RootPotential::quantum - 4 * distance));
            for (int entry = 0; entry < 6; ++entry) {
                const int x = state.tiles[y].nbr[entry];
                const auto c = incoming[y][entry];
                if (x < 0 || x >= state.tile_count || c.march == 0) continue;
                const int trial = distance + c.march + c.defense + c.entropy;
                auto& pred = field.nodes[x];
                if (pred.distance >= 0 && trial >= pred.distance) {
                    if (trial != pred.distance || state.tiles[y].world_tile >= state.tiles[pred.parent].world_tile)
                        continue;
                } else {
                    if (pred.distance >= 0) queue.erase(x, pred.distance);
                    queue.insert(x, trial);
                }
                pred.distance = trial;
                pred.parent = y;
                pred.march = end.march + c.march;
                pred.defense = end.defense + c.defense;
                pred.entropy = end.entropy + c.entropy;
            }
        }
    }
}

void build_root_potential(ClusterContext& ctx, const CombatSnapshot& board, const CombatDefinitions& defs,
                          int round, const FrontOrder* order, std::span<const std::uint8_t> vis,
                          const TheaterBeliefState* belief) {
    const int lambda = wavefront_lambda(ctx.w_def);
    if (!lambda || !order || !belief || belief->country != ctx.country || belief->round != round ||
        order->mission != FrontMission::advance || !ctx.city_industry || vis.size() != board.tiles.size()) return;
    const auto& directives = board.countries.at(ctx.country).theater_directives;
    const auto directive = directives.find(order->sector);
    const bool current_directive = directive != directives.end() && directive->second.mission == order->mission &&
        directive->second.target == order->target && directive->second.reviewed_round == round;
    const bool local_advisor = !board.countries.at(ctx.country).ai_controlled && !board.delegated_turn &&
        board.player_sector >= 0 && order->sector == board.player_sector && order->reviewed_round == round;
    if (!current_directive && !local_advisor) return;
    const auto& st = ctx.initial_state;
    const int target = ctx.tile_map.find(order->target);
    if (target < 0 || target >= st.tile_count) return;
    const auto& objective = board.tiles[order->target];
    if (!objective.active || objective.terrain_id == 1 ||
        (objective.country && countries_allied(board, ctx.country, *objective.country))) return;
    int reference = -1;
    for (int i = 0; i < st.friendly_count; ++i) {
        const auto category = st.friendlies[i].category;
        if (mobile_land(ctx, i) && (category == ArmyCategory::infantry || category == ArmyCategory::cavalry)) {
            reference = i;
            break;
        }
    }
    if (reference < 0) return;
    const auto& unit = *board.tiles[ctx.friendly_world_tiles[reference]].unit;
    const int budget = unit_max_movement_value(defs, unit);
    if (budget <= 0) return;
    const auto& ref = st.friendlies[reference];
    auto& field = ctx.root_potential;
    WaveEdges incoming{};
    std::array<bool, kMaxClusterTiles> traversable{};
    for (int i = 0; i < st.tile_count; ++i) {
        const auto& local = st.tiles[i];
        const int world = local.world_tile;
        const auto& cell = board.tiles[world];
        if (!cell.active || cell.terrain_id == 1) continue;
        const auto view = query_epistemic_tile(board, defs, ctx.country, vis, belief, world, round);
        auto& knowledge = field.nodes[i].knowledge;
        int hp = 0, entropy = 1000;
        if (view.directly_visible) {
            knowledge = FieldKnowledge::visible;
            hp = view.strength;
            entropy = 0;
        } else if (auto it = belief->tile_beliefs.find(world); it != belief->tile_beliefs.end()) {
            knowledge = FieldKnowledge::posterior;
            hp = it->second.expected_strength;
            entropy = std::clamp(it->second.entropy_milli, 0, 1000);
        } else if (view.unobserved_site_prior > 0) {
            knowledge = FieldKnowledge::prior_only;
            hp = view.unobserved_site_prior;
        }
        const bool guarded = view.directly_visible && view.has_hostile_unit;
        traversable[i] = !guarded;
        if (guarded && i != target) continue;
        MovementQuery query{ctx.country, !(guarded && i == target), -1, vis, MovementVisibilityMode::fog_mask_units};
        const int defense = (8 * 5 * std::clamp(hp, 0, 200) + 999) / 1000;
        for (int entry = 0; entry < 6; ++entry) {
            if (local.nbr[entry] < 0) continue;
            int b = movement_entry_cost(board, defs, world, entry, ref.category, false, ref.geography, query);
            if (b < 0) continue;
            if ((local.river_edges & ~local.bridge_edges) & (1U << entry)) b = budget;
            const auto t = (16LL * std::min(b, budget) + budget - 1) / budget;
            incoming[i][entry] = {static_cast<std::uint8_t>(std::max(1LL, t)), static_cast<std::uint8_t>(defense),
                                  static_cast<std::uint8_t>((4 * entropy + 999) / 1000)};
        }
    }
    for (int y = 0; y < st.tile_count; ++y) for (int d = 0; d < 6; ++d) {
        const int x = st.tiles[y].nbr[d];
        if (x < 0 || !traversable[x]) incoming[y][d] = {};
    }
    reverse_wavefront(st, incoming, target, field);
    field.slots = st.friendly_count;
    for (int i = 0; i < field.slots; ++i) {
        const int start = st.friendlies[i].tile_idx;
        field.starts[i] = st.friendlies[i].tile_idx;
        if (start >= 0 && start < st.tile_count && mobile_land(ctx, i) && field.nodes[start].distance >= 0) {
            field.weights[i] = 1;
            ++field.weight_sum;
        }
    }
    field.lambda = field.weight_sum ? lambda : 0;
}

LeafEndpoints leaf_endpoints(const RootPotential& field, const LocalClusterState& state, int horizon) noexcept {
    LeafEndpoints leaf;
    leaf.horizon = horizon;
    for (int i = 0; i < field.slots; ++i) {
        const auto& unit = state.friendlies[i];
        leaf.tile[i] = unit.alive && i < state.friendly_count ? unit.tile_idx : std::int8_t{-1};
    }
    return leaf;
}

std::int64_t potential_numerator(const RootPotential& f, const LeafEndpoints& leaf) noexcept {
    const auto p = [&](int i) -> std::int64_t { return i >= 0 && i < kMaxClusterTiles ? f.potential[i] : 0; };
    std::int64_t delta = 0;
    for (int u = 0; u < f.slots; ++u)
        delta += f.weights[u] * (p(leaf.tile[u]) - p(f.starts[u]));
    return f.lambda * delta;
}

std::int64_t wavefront_key(const RootPotential& f, int base, std::int64_t numerator) noexcept {
    if (base == std::numeric_limits<int>::min()) return std::numeric_limits<std::int64_t>::min();
    if (!f.weight_sum || !f.lambda) return base;
    return std::int64_t{base} * f.weight_sum * RootPotential::quantum + numerator;
}

void rank_wavefront_leaf(const RootPotential& field, OepGenome& g, const LeafEndpoints& leaf) noexcept {
    g.potential_delta = potential_numerator(field, leaf);
    g.rank_key = wavefront_key(field, g.total_score, g.potential_delta);
}
} // namespace ew4::rules::oep_detail
