// Standalone differential of the internal final edge on generated maps.
// Compile with the production portfolio in this translation unit, not twice.
#include "rules/ai_oep_portfolio.cpp"
#include "rules/theater_reachability.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace ew4::rules;

struct Stream {
    std::uint32_t x = 173U;
    int pick(unsigned n) { x = x * 1664525U + 1013904223U; return int((x >> 8U) % n); }
};

int main() try {
    using namespace oep_detail;
    Stream rng;
    rng.x = 182817U;
    int reached = 0, tested = 0, overspent = 0, free_steps = 0, masked = 0, detours = 0, mismatch = 0;
    constexpr int source = 31;
    for (int k = 0; k < 3072; ++k) {
        const ArmyCategory kind = std::array{ArmyCategory::infantry, ArmyCategory::artillery,
                                             ArmyCategory::cavalry, ArmyCategory::navy}[k % 4];
        const bool uniform = k % 8 < 4;
        const bool ship = kind == ArmyCategory::navy;
        const bool passenger = !ship && !uniform && ((k / 8) % 3 == 1);
        const bool diplomacy = (k / 8) % 2 == 0;
        const int points = 1 + rng.pick(13);
        CombatDefinitions defs;
        defs.armies.push_back({0, kind, 0, 1, 5, 0, 1, kind == ArmyCategory::artillery ? 2 : 1, 100, points});
        defs.terrain_movement[0] = uniform ? 2 : 1 + rng.pick(4);
        CombatSnapshot board{{9, 7, (k / 8) % 4 < 2}, {}, {}};
        board.dynamic_battlefield = !uniform;
        board.city_industry = diplomacy;
        board.countries[0] = {1, false, 0};
        board.countries[1] = {2, true, 0};
        board.countries[2] = {1, true, 0};
        if (diplomacy) {
            board.diplomacy[{0,1}].status = DiplomaticStatus::war;
            board.diplomacy[{0,2}].status = static_cast<DiplomaticStatus>(1 + k % 4);
        }
        board.tiles.resize(63);
        CombatUnitSnapshot mover{0,100,100,0,0,0,{}};
        mover.movement = points;
        mover.transported = passenger;
        std::vector<std::uint8_t> vis(board.tiles.size(), 1);
        for (int id = 0; id < 63; ++id) {
            auto& t = board.tiles[id];
            t.country = rng.pick(3);
            t.active = rng.pick(9) != 0;
            t.terrain_id = ship || (!uniform && rng.pick(4) == 0) ? 1 : 0;
            t.movement_cost = uniform ? 2 : rng.pick(8);
            if (t.active && rng.pick(4) == 0) {
                t.unit = mover;
                if (diplomacy && rng.pick(3) == 0) t.guest_country = 2;
            }
            if (!uniform) {
                t.river_edges = static_cast<std::uint8_t>(rng.pick(64));
                t.bridge_edges[rng.pick(3)] = static_cast<std::uint8_t>(rng.pick(64));
                t.sea_blocked_edges = static_cast<std::uint8_t>(rng.pick(64));
                if (!ship && rng.pick(9) == 0) {
                    t.installation = 0;
                    t.installation_durability = 80;
                }
            }
            vis[id] = std::uint8_t(rng.pick(4) != 0);
        }
        auto& origin = board.tiles[source];
        origin.active = true;
        origin.country = 0;
        origin.guest_country.reset();
        origin.terrain_id = ship || passenger ? 1 : 0;
        origin.unit = mover;
        vis[source] = 1;
        SimUnit u{};
        u.category = kind;
        u.transported = passenger;
        const MovementQuery actual{0, true, -1, vis};
        const auto march = query_movement(board, defs, source, actual);
        const auto open = query_movement(board, defs, source, {0, false, -1, vis});
        for (int target = 0; target < 63; ++target) {
            if (target == source) continue;
            const auto& t = board.tiles[target];
            if (!t.active || !t.unit || !vis[target]) continue;
            if (std::ranges::find(march.nodes, target, &MovementNode::tile) != march.nodes.end()) continue;
            const MovementOccupancy cleared{target, std::nullopt};
            const auto after = query_movement(board, defs, source, {0, true, -1, vis,
                MovementVisibilityMode::restrict_to_visible, {&cleared, 1}});
            const auto path = after.path_to(target);
            const bool allowed = !path.empty();
            const bool predicted = reachable_after_clear(board, defs, 0, vis, u, march, target);
            ++tested;
            reached += allowed;
            detours += allowed && path != open.path_to(target);
            overspent += allowed && std::ranges::find(after.nodes, target, &MovementNode::tile)->remaining < 0;
            free_steps += !t.movement_cost;
            masked += !allowed && !open.path_to(target).empty();
            if (predicted != allowed && ++mismatch < 7) std::cerr << k << " " << target << "\n";
        }
    }
    std::cout << tested << ' ' << reached << ' ' << detours << ' ' << overspent << ' ' << free_steps
              << ' ' << masked << ' ' << mismatch << '\n';
    return mismatch ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 2;
}
