#include "rules/ai_coastal.hpp"
#include "rules/ai_allegiance.hpp"


#include <algorithm>
#include <limits>
#include <queue>

namespace ew4::rules {
namespace {
bool has_coast(const CombatSnapshot& board, int tile) {
    for (int n : board.grid.neighbors(tile))
        if (n >= 0 && board.tiles[n].active && board.tiles[n].terrain_id == 1) return true;
    return false;
}

int landing_objective(const CombatSnapshot& board, int group, int convoy, const FrontOrder& front) {
    int best = -1, best_value = std::numeric_limits<int>::min();
    // Use the same point of reference for the ship and the embarked unit.
    const int width = board.grid.width;
    constexpr int radius = 12;
    const int col = convoy % width, row = convoy / width;
    for (int y = std::max(0,row-radius); y <= std::min(board.grid.height-1,row+radius); ++y) {
        for (int dx = -radius; dx <= radius; ++dx) {
            int x = col + dx;
            if (board.grid.wrap_east_west) x = (x % width + width) % width;
            if (x < 0 || x >= width) continue;
            const int id = y*width+x;
            const auto& site = board.tiles[id];
            if (!site.active || !site.construction || site.construction->type != 0 ||
                !hostile(group,group_of(board,site)) || !has_coast(board,id)) continue;
            const int distance = board.grid.distance(convoy,id);
            if (distance > radius) continue;
            const int value = (front.target == id ? 55 : 0) + (site.objective == 1 ? 18 : 0)
                + (site.construction->capital_id >= 0 ? 8 : 0) + 2*site.construction->level - 5*distance;
            if (value > best_value) { best_value = value; best = id; }
        }
    }
    return best;
}
}

std::optional<CoastalAssignment> coastal_assignment(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country,
    int source, const FrontOrder& front, std::span<const int> landings) {
    const auto& origin = board.tiles[source];
    const auto& unit = *origin.unit;
    const auto& army = defs.armies.at(unit.definition_index);
    const bool ship = army.category == ArmyCategory::navy;
    if (!ship && (!unit.transported || army.category == ArmyCategory::fort)) return {};
    if (front.mission != FrontMission::advance && board.grid.distance(source,front.target) <= 12) return {};
    const auto& nation = board.countries.at(country);
    int partner = -1, nearest = 9;
    for (int tile : nation.territory_order) {
        const auto& other = board.tiles[tile];
        if (tile == source || !other.unit) continue;
        const auto kind = defs.armies.at(other.unit->definition_index).category;
        if (ship ? (!other.unit->transported || kind == ArmyCategory::navy || kind == ArmyCategory::fort)
                 : kind != ArmyCategory::navy) continue;
        const int d = board.grid.distance(source,tile);
        if (d < nearest) { nearest = d; partner = tile; }
    }
    if (partner < 0) return {};
    const int target = landing_objective(board,nation.relationship_group,ship ? partner : source,front);
    if (target < 0 || board.grid.distance(source,target) > 18) return {};
    // A ship holds a firing tile while the other unit moves ashore. The
    // occupying unit can enter the city itself after the garrison is gone.
    const bool occupied = board.tiles[target].unit.has_value();
    const auto on_station = [&](int id) {
        const int range = board.grid.distance(id,target);
        const bool in_range = range >= army.minimum_range && range <= army.maximum_range;
        if (ship) return board.tiles[id].terrain_id == 1 && in_range;
        if (occupied) return board.tiles[id].terrain_id != 1 && in_range;
        return id == target;
    };
    if (on_station(source)) return CoastalAssignment{target,source};
    // Work backwards from every usable approach. Start each edge at its real
    // departure hex so coast restrictions use the same entry side as movement.
    const int radius = board.grid.distance(source,target) + 4;
    std::queue<int> frontier;
    std::vector<int> distance(board.tiles.size(),-1);
    const auto seed = [&](int tile) {
        if (distance[tile] >= 0 || !board.tiles[tile].active || board.tiles[tile].unit || !on_station(tile)) return;
        distance[tile] = 0;
        frontier.push(tile);
    };
    if (!ship && !occupied) seed(target);
    else {
        const int range = std::max(1,army.maximum_range);
        std::vector<int> ring{target};
        for (int step = 0;step < range;++step) {
            std::vector<int> next;
            for (int tile : ring) {
                for (int n : board.grid.neighbors(tile)) {
                    if (n < 0 || board.grid.distance(target,n) != step+1 ||
                        std::find(next.begin(),next.end(),n) != next.end()) continue;
                    next.push_back(n);
                    seed(n);
                }
            }
            ring = std::move(next);
        }
    }
    const MovementQuery movement{country,true,-1};
    while (!frontier.empty() && distance[source] < 0) {
        const int here = frontier.front();
        frontier.pop();
        const auto neighbors = board.grid.neighbors(here);
        for (int edge = 0; edge < 6; ++edge) {
            const int next = neighbors[edge];
            if (next < 0 || distance[next] >= 0 || !board.tiles[next].active ||
                board.grid.distance(next,target) > radius) continue;
            if (ship && board.tiles[next].terrain_id != 1) continue;
            if (board.tiles[next].unit && next != source) continue;
            if (movement_entry_cost(board,defs,here,edge,army.category,unit.transported,false,movement) < 0) continue;
            distance[next] = distance[here]+1;
            frontier.push(next);
        }
    }
    if (distance[source] < 0) return {};
    int waypoint = source;
    for (int tile : landings) {
        if (distance[tile] < 0 || distance[tile] >= distance[waypoint]) continue;
        waypoint = tile;
    }
    if (waypoint == source) return {};
    return CoastalAssignment{target,waypoint};
}
} // namespace ew4::rules
