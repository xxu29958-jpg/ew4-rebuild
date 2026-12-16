#include "rules/supply_projection.hpp"

#include "algorithms/conditional_paths.hpp"
#include "rules/field_supply.hpp"
#include "rules/supply_travel.hpp"
#include "rules/theater_belief.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <unordered_map>

namespace ew4::rules::supply {
namespace {
using Paths = algorithms::ConditionalPaths;
using Mask = Paths::Mask;
constexpr int budget = theater_land_supply_limit;
static_assert(theater_sea_supply_limit >= budget);

struct Vertex {
    int tile, radius;
    int offer = -1;
    int option = -1;
    bool pass = false;
    bool capture = false;
    // A single clearance can lift a screen only if all contributions
    // came from one and the same eligible formation.
    int blocker = -1;
    void screen(int origin) {
        if (blocker == -1) blocker = origin;
        else if (blocker != origin) blocker = -2;
    }
};

struct Step {
    int from, to;
    int normal, screened;
};
} // namespace

std::vector<Restoration> estimate_restorations(const CombatSnapshot& board, const CombatDefinitions& defs,
                                              int country, std::span<const std::uint8_t> visible,
                                              int land_target) {
    board.grid.require_tile(land_target);
    if (board.tiles[land_target].terrain_id == 1 || !board.countries.contains(country) ||
        !board.city_industry || visible.size() != board.tiles.size())
        throw std::invalid_argument("incomplete land supply observation");

    // Each step costs at least one. Any walk ending on land within the
    // limit fits in this disk, even via a port. The outer ring contributes
    // screening only. Traverse the public grid in the original BFS order.
    std::vector<Vertex> area{{land_target, 0}};
    std::unordered_map<int, int> index{{land_target, 0}};
    int count = 0;
    for (std::size_t i = 0; i < area.size(); ++i) {
        const int radius = area[i].radius;
        if (radius > budget) break;
        ++count;
        for (int tile : board.grid.neighbors(area[i].tile)) {
            if (tile >= 0 && index.emplace(tile, static_cast<int>(area.size())).second)
                area.push_back({tile, radius + 1});
        }
    }

    std::vector<Restoration> rows(1);
    bool any_source = false;
    for (int i = 0; i < static_cast<int>(area.size()); ++i) {
        auto& v = area[i];
        const auto& t = board.tiles[v.tile];
        if (!t.active) continue;
        const bool seen = is_tile_directly_visible(board, visible, v.tile);
        const bool sea = t.terrain_id == 1;
        const bool opponent = seen && t.unit && t.force_country() &&
                              countries_hostile(board, country, *t.force_country());
        if (opponent && screens(t, defs)) {
            for (int nb : board.grid.neighbors(v.tile)) {
                const auto it = index.find(nb);
                if (it != index.end() && it->second < count && (board.tiles[nb].terrain_id == 1) == sea)
                    area[it->second].screen(i);
            }
        }
        if (i >= count || (seen && t.fire > 0)) continue;
        // Land and site ownership are public. Open-sea ownership can reveal
        // a ship. No access treaty grants sight of fire or hub condition.
        const auto owner = (seen || !sea || t.construction) ? t.country : std::nullopt;
        v.pass = !owner || countries_can_pass(board, country, *owner);
        v.capture = owner && countries_hostile(board, country, *owner);
        if (i && seen && !sea && (v.capture || opponent)) {
            v.option = static_cast<int>(rows.size());
            rows.push_back({v.tile, -1});
        }
        if (owner && (*owner == country || countries_share_supply_port(board, country, *owner)) &&
            working_hub(t, board.dynamic_battlefield, seen)) {
            v.offer = *owner == country ? 0 : 1;
            any_source = true;
        }
    }
    if (!any_source) return rows;

    std::vector<Step> steps;
    for (int i = 0; i < count; ++i) {
        const auto& u = area[i];
        if (!u.pass && !(u.capture && u.option >= 0)) continue;
        const auto& a = board.tiles[u.tile];
        const auto around = board.grid.neighbors(u.tile);
        for (int e = 0; e < 6; ++e) {
            if (around[e] < 0) continue;
            const int j = index.at(around[e]);
            if (j >= count) continue;
            const auto& v = area[j];
            if (!v.pass && !(v.capture && v.option >= 0)) continue;
            const auto& b = board.tiles[v.tile];
            if (!permits_crossing(board, country, a, b, e)) continue;
            // A hostile fort's owner bars passage. After capture the
            // installation no longer belongs to a hostile owner.
            steps.push_back({i, j, step(a, b, e, false, false), step(a, b, e, true, false)});
        }
    }

    const int total = static_cast<int>(rows.size());
    for (int begin = 0; begin < total; begin += 64) {
        const int width = std::min(64, total - begin);
        Paths graph(count, width, budget);
        const auto flag = [=](int option) -> Mask {
            if (option < begin || option >= begin + width) return 0;
            return Mask{1} << (option - begin);
        };
        for (int i = 0; i < count; ++i) {
            const auto& v = area[i];
            const Mask enter = v.pass ? graph.all() : v.capture ? flag(v.option) : 0;
            if (enter) graph.allow(i, {enter, budget});
            if (v.offer >= 0) graph.source(i, {graph.all(), v.offer});
        }
        for (const auto& s : steps) {
            const int blocker = area[s.to].blocker;
            const Mask clear = blocker == -1 ? graph.all() :
                               blocker < 0 ? 0 : flag(area[blocker].option);
            if (clear == graph.all()) graph.edge(s.from, s.to, {clear, s.normal});
            else if (!clear) graph.edge(s.from, s.to, {graph.all(), s.screened});
            else graph.edge(s.from, s.to, std::array{Paths::Band{clear, s.normal},
                                                      Paths::Band{graph.all() ^ clear, s.screened}});
        }
        // A bounded disk has at most 1+3r(r+1) vertices, also on a
        // cylindrical grid. Incomplete evaluation cannot imply disconnection.
        constexpr std::size_t max_cells = (1 + 3 * budget * (budget + 1)) * (budget + 1);
        const auto result = graph.solve(max_cells);
        if (!result) throw std::logic_error("unexpected supply disk size");
        for (int i = 0; i < width; ++i)
            rows[begin + i].cost = result->distance(0, i).value_or(-1);
    }
    return rows;
}
} // namespace ew4::rules::supply
