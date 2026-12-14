// Paired observer over complete local states. No map assets or game saves.
#include "rules/ai_oep_internal.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>

using namespace ew4::rules;
using namespace ew4::rules::oep_detail;

namespace {
struct Stream {
    std::uint32_t cursor = 47081;
    int draw(int width) {
        cursor ^= cursor << 13;
        cursor ^= cursor >> 17;
        cursor ^= cursor << 5;
        return static_cast<int>(cursor % static_cast<unsigned>(width));
    }
};
constexpr std::array<int, 11> prices{0, 0, 1, 2, 3, 7, 16, 17, 119, 121, std::numeric_limits<int>::max()};

void prepare(ClusterContext& c, Stream& random, int sample) {
    c.initial_state.tile_count = sample % 3 ? kMaxClusterTiles : random.draw(kMaxClusterTiles)+1;
    c.theater_rollout = (sample & 1) != 0;
    c.dynamic_battlefield = (sample & 2) != 0;
    c.passage.theater_diplomacy = c.theater_rollout && (sample & 4);
    c.passage.rights[1].transit = 1;
    c.passage.rights[1].hostile = 0x1ffe;
    c.passage.rights[2].transit = 0x1ffe;
    c.passage.rights[2].hostile = 1;
    c.passage.rights[3].transit = 1;
    c.inf_move_cost = sample % 13 == 1 ? prices[random.draw(11)] : 2;
    const auto n = c.initial_state.tile_count;
    for (int i=0; i<n; ++i) {
        auto& t = c.initial_state.tiles[i];
        for (int d=0; d<6; ++d) {
            constexpr int delta[]{1, 11, 10, -1, -11, -10};
            const int v = i + delta[d];
            if (v >= 0 && v < n) t.nbr[d] = static_cast<std::int8_t>(v);
        }
        t.terrain_id = random.draw(5) ? 0 : 1;
        t.host = static_cast<std::uint8_t>(random.draw(5));
        t.owner_side = static_cast<std::int8_t>(t.host % 4);
        t.force = static_cast<std::uint8_t>(random.draw(3)+1);
        t.occupant_side = random.draw(7) ? 0 : static_cast<std::int8_t>(t.force);
        t.installation = static_cast<std::int8_t>(random.draw(5)-1);
        constexpr int dur[]{0,29,30,69,70,100};
        t.installation_durability = static_cast<std::int8_t>(dur[random.draw(6)]);
        t.river_edges = random.draw(8) ? 0 : static_cast<std::uint8_t>(random.draw(64));
        t.bridge_edges = static_cast<std::uint8_t>(random.draw(64));
        t.sea_blocked_edges = random.draw(3) ? 0 : static_cast<std::uint8_t>(random.draw(64));
        const int raw = prices[random.draw(11)];
        c.terrain_costs[i] = c.theater_rollout ? raw : std::clamp(raw, 1, 16);
        c.has_free_land |= t.terrain_id != 1 && c.terrain_costs[i] == 0;
    }
}
}

int main(int argc, char** argv) {
    if (argc!=2) return 1;
    std::ofstream out(argv[1], std::ios::binary);
    Stream random;
    int calls=0, stops=0;
    std::int64_t elapsed=0;
    for (int sample=0; sample<1024; ++sample) {
        ClusterContext ctx{};
        prepare(ctx, random, sample);
        auto& state = ctx.initial_state;
        const auto start = static_cast<std::int8_t>(random.draw(state.tile_count));
        auto& origin = state.tiles[start];
        origin.occupant_slot = static_cast<std::int8_t>(random.draw(kMaxClusterEnemy));
        for (int side : {1,2}) {
            origin.occupant_side = static_cast<std::int8_t>(side);
            origin.force = static_cast<std::uint8_t>(side);
            for (auto kind : {ArmyCategory::infantry, ArmyCategory::cavalry, ArmyCategory::navy})
                for (int points : {1,2,7,19,120})
                    for (bool transport : {false,true}) {
                        SimUnit actor{};
                        actor.alive = true;
                        actor.tile_idx = start;
                        actor.category = kind;
                        actor.movement = static_cast<std::int16_t>(points);
                        actor.transported = transport;
                        actor.geography = sample % 9 == 2;
                        std::array<std::int8_t,kMaxClusterTiles> reached{};
                        const auto a = std::chrono::steady_clock::now();
                        const int n = sim_reachable_vacant_tiles(ctx,state,actor,static_cast<std::int8_t>(side),reached);
                        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-a).count();
                        if (n < 0 || n >= state.tile_count) return 2;
                        for (int j=0; j<n; ++j)
                            if (reached[j] < 0 || reached[j] >= state.tile_count || reached[j] == start ||
                                (j && reached[j-1]>=reached[j]) || state.tiles[reached[j]].occupant_side) return 3;
                        out.put(static_cast<char>(n));
                        out.write(reinterpret_cast<const char*>(reached.data()),n);
                        stops+=n;
                        ++calls;
                    }
        }
    }
    out.close();
    std::cout<<"calls "<<calls<<" stops "<<stops<<" aggregate_ns "<<elapsed<<'\n';
    return out ? 0 : 4;
}
