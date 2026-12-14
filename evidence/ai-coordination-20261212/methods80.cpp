// Deterministic synthetic inputs for the production crossover and presentation paths.
#include "rules/ai_oep_internal.hpp"
#include "presentation/battle_motion.hpp"
#include <bit>
#include <iostream>
#include <memory>

using namespace ew4::rules::oep_detail;
using namespace ew4::presentation;

static void genes() {
    auto ctx = std::make_unique<ClusterContext>();
    SplitMix64 source{1903};
    for (int trial = 0; trial < 8192; ++trial) {
        const int n = 1 + trial % kMaxClusterFriendly;
        ctx->initial_state.friendly_count = n;
        ctx->initial_state.enemy_count = 1 + source.next_int(6);
        ctx->initial_state.tile_count = 12;
        OepGenome a{}, b{};
        for (int i = 0; i < 12; ++i) ctx->initial_state.tiles[i].city_value = source.chance(40) ? 60 : 0;
        for (int i = 0; i < n; ++i) {
            auto& actor = ctx->initial_state.friendlies[i];
            actor.start_tile_idx = static_cast<std::int8_t>(i);
            a.order[i] = b.order[i] = static_cast<std::int8_t>(i);
            const int actions = ctx->action_counts[i] = 1 + source.next_int(6);
            const int secondary = ctx->blitz_counts[i] = 1 + source.next_int(3);
            for (int k = 0; k < actions; ++k) {
                auto& x = ctx->actions[i][k];
                x = {};
                if (!k) continue;
                x.kind = static_cast<OepActionKind>(1 + source.next_int(3));
                x.landing_idx = static_cast<std::int8_t>(source.next_int(12));
                x.requires_vacant_landing = x.landing_idx < n && x.landing_idx != i;
                x.is_retreat = source.chance(50);
                x.is_objective_capture = source.chance(10);
                if (x.kind != OepActionKind::move_only) {
                    x.target_enemy_slot = static_cast<std::int8_t>(source.next_int(ctx->initial_state.enemy_count));
                    x.target_idx = static_cast<std::int8_t>(source.next_int(12));
                }
            }
            for (auto* parent : {&a, &b}) {
                parent->action_idx[i] = static_cast<std::int8_t>(source.next_int(actions));
                parent->blitz_idx[i] = static_cast<std::int8_t>(source.next_int(secondary));
                std::swap(parent->order[i], parent->order[source.next_int(i + 1)]);
            }
        }
        SplitMix64 rng{source.next()};
        auto child = crossover_and_mutate(*ctx, a, b, rng);
        std::cout << "C " << trial << ' ' << child.signature << ' ' << rng.state;
        for (int i = 0; i < n; ++i)
            std::cout << ' ' << int(child.order[i]) << ',' << int(child.action_idx[i]) << ',' << int(child.blitz_idx[i]);
        std::cout << '\n';
    }
}

static void samples(std::span<const MotionSample> track) {
    for (const auto& t : track)
        std::cout << ' ' << std::bit_cast<std::uint32_t>(t.at.x) << ',' << std::bit_cast<std::uint32_t>(t.at.y)
                  << ',' << std::bit_cast<std::uint32_t>(t.roll);
    std::cout << '\n';
}

int main() {
    std::ios::sync_with_stdio(false);
    genes();
    SplitMix64 rng{317};
    for (int trial = 0; trial < 4096; ++trial) {
        std::vector<PathTile> path;
        const int type = trial % 5 == 0 ? -1 : 14 + trial % 4;
        for (int k = 0; k < trial % 11; ++k) {
            const int v = rng.next_int(1000);
            const auto point = k && rng.chance(8) ? path.back().center : map_center(v, 40);
            path.push_back({point, rng.chance(type < 0 ? 15 : 85), rng.chance(18) ? rng.next_int(3) - 1 : 0,
                            rng.chance(12)});
        }
        std::cout << "P " << trial;
        samples(movement_track(path, type));
        const auto from = map_center(rng.next_int(1000), 40);
        const auto to = map_center(rng.next_int(1000), 40);
        auto shot = shot_track(from, to,
                               (trial % 2) != 0, static_cast<ShotKind>(trial % 3));
        std::cout << "A " << trial << ' ' << shot.flight_ms << ' ' << std::bit_cast<std::uint32_t>(shot.recoil);
        samples(shot.samples);
    }
}
