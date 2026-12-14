// Isolated generated terrain, no game assets or match simulation.
// Link against the same production rules and print every ordered result.
#include "rules/movement.hpp"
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

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("output filename required");
    std::ofstream out(argv[1], std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    Stream rng;
    int legs = 0, nodes = 0, plans = 0, reachable = 0;
    constexpr int source = 31;
    for (int k = 0; k < 192; ++k) {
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
            if (t.active && rng.pick(7) == 0) {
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
        const std::array<MovementOccupancy, 2> bypass{{{30, std::nullopt}, {32, 1}}};
        for (auto mode : {MovementVisibilityMode::unrestricted, MovementVisibilityMode::restrict_to_visible,
                          MovementVisibilityMode::fog_mask_units}) {
            for (int opt = 0; opt < 4; ++opt) {
                MovementQuery query{0, opt != 1, opt == 2 ? 2 * points : -1, vis, mode};
                if (opt == 3) query.occupancy = bypass;
                const auto entry = query_movement(board, defs, source, query);
                out << "L " << k << ' ' << int(mode) << ' ' << opt << ' ' << entry.capacity_reached;
                ++legs;
                for (auto n : entry.nodes) {
                    out << " | " << n.tile << ' ' << n.parent << ' ' << n.from << ' ' << n.remaining;
                    ++nodes;
                }
                out << " D";
                for (int v : entry.destinations) out << ' ' << v;
                out << '\n';
            }
        }
        theater_search::ReachabilityCache lookup(board, defs, vis, 4);
        auto record = [&](int dest, const auto& route) {
            ++plans;
            if (route.turns < 99) ++reachable;
            out << "P " << k << ' ' << dest << ' ' << route.turns;
            for (int v : route.tiles) out << ' ' << v;
            out << '\n';
        };
        for (int t = 0; t < 63; ++t) {
            const int dest = k % 2 ? t : 62-t;
            record(dest, lookup.route(source, dest));
            record(dest, lookup.route_attack(source, dest));
            record(dest, lookup.route_threat(source, dest));
            record(dest, lookup.route_virtual(source, dest, 0, kind, points, passenger));
        }
    }
    out.close();
    std::cout << "legs " << legs << " nodes " << nodes << " routes " << plans << " reached " << reachable << '\n';
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
