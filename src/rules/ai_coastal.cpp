#include "rules/ai_coastal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_joint_tree.hpp"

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

int landing_objective(const CombatSnapshot& board, int country, int convoy, const FrontOrder& front,
                      std::span<const std::uint8_t> visible) {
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
            const bool valid_type = site.construction &&
                (board.city_industry ? (site.construction->type >= 0 && site.construction->type <= 2)
                                     : (site.construction->type == 0));
            const bool hostile_site = is_tile_directly_visible(board, visible, id)
                                          ? tile_hostile_to(board, country, site)
                                          : (site.country && countries_hostile(board, country, *site.country));
            if (!site.active || !valid_type || !hostile_site || !has_coast(board,id)) continue;
            const int distance = board.grid.distance(convoy,id);
            if (distance > radius) continue;
            const int city_pref = (board.city_industry && site.construction->type == 0) ? 6 : 0;
            const int value = (front.target == id ? 55 : 0) + (site.objective == 1 ? 18 : 0)
                + (site.construction->capital_id >= 0 ? 8 : 0) + city_pref + 2*site.construction->level - 5*distance;
            if (value > best_value) { best_value = value; best = id; }
        }
    }
    return best;
}
}

bool targets_hostile_fleet(const CombatSnapshot& board,int country,const FrontOrder& order) {
    if (order.target < 0 || order.mission != FrontMission::advance) return false;
    const auto& site=board.tiles.at(order.target);
    return site.terrain_id==1 && site.unit && !site.construction && tile_hostile_to(board, country, site);
}

bool targets_hostile_fleet(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                           const FrontOrder& order, std::span<const std::uint8_t> visible,
                           const TheaterBeliefState* belief) {
    if (order.target < 0 || order.mission != FrontMission::advance) return false;
    const auto& site = board.tiles.at(order.target);
    if (site.terrain_id != 1 || site.construction) return false;
    if (!board.city_industry) return site.unit && tile_hostile_to(board, country, site);
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (vis.empty() && board.countries.contains(country)) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    const auto ev = query_epistemic_tile(board, defs, country, vis, belief, order.target);
    return ev.has_hostile_unit;
}

void assign_overseas_expedition(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                const FrontOrder& previous, FrontOrder& next,
                                std::span<const std::uint8_t> visible,
                                const TheaterBeliefState* belief) {
    if (next.target < 0 || next.mission != FrontMission::advance) return;
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (board.city_industry && vis.empty() && board.countries.contains(country)) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    const auto& objective = board.tiles[next.target];
    const bool sea_target = objective.terrain_id == 1;
    const bool continuing = previous.target == next.target && (previous.expedition_transport || previous.expedition_ship);
    const int min_approach = board.city_industry ? 10 : 22;
    if (sea_target) {
        if (!targets_hostile_fleet(board, defs, country, next, vis, belief)) return;
    } else if ((next.approach <= min_approach && !continuing) || !has_coast(board,next.target)) {
        return;
    }
    const auto& nation = board.countries.at(country);
    const bool protect_human_sector = board.city_industry && !nation.ai_controlled && board.player_sector >= 0;
    int ship_cost = std::numeric_limits<int>::max(), transport_cost = ship_cost;
    for (int id : formation_tiles(board, country)) {
        const auto& site = board.tiles[id];
        if (!site.unit) continue;
        const auto& unit = *site.unit;
        if (protect_human_sector) {
            const int unit_sec = unit.command_sector >= 0 ? unit.command_sector : site_sector(board, id);
            if (unit_sec == board.player_sector) continue;
        }
        const auto category = defs.armies.at(unit.definition_index).category;
        const bool ship = category == ArmyCategory::navy;
        if ((!ship && (sea_target || !unit.transported)) || category == ArmyCategory::fort || unit.identity == 0 ||
            unit.identity == next.reserve_unit || unit.morale == -3 || std::int64_t{unit.strength}*2 < unit.maximum_strength ||
            reserve_ai_garrison(board, defs, id, true, vis)) continue;
        int cost = 3 * board.grid.distance(id,next.target);
        if (!ship && site.terrain_id != 1) cost += 4;
        if (continuing && unit.identity == (ship ? previous.expedition_ship : previous.expedition_transport)) cost -= 24;
        int& best = ship ? ship_cost : transport_cost;
        if (cost >= best) continue;
        best = cost;
        if (ship) next.expedition_ship = unit.identity;
        else next.expedition_transport = unit.identity;
    }
}

std::optional<CoastalAssignment> coastal_assignment(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country,
    int source, const FrontOrder& front, std::span<const int> landings,
    std::span<const std::uint8_t> visible, const TheaterBeliefState* belief) {
    const auto& origin = board.tiles[source];
    const auto& unit = *origin.unit;
    const auto& army = defs.armies.at(unit.definition_index);
    const bool ship = army.category == ArmyCategory::navy;
    if (!ship && (!unit.transported || army.category == ArmyCategory::fort)) return {};
    if (front.mission != FrontMission::advance && board.grid.distance(source,front.target) <= 12) return {};
    const auto& nation = board.countries.at(country);
    const bool expedition = unit.identity && unit.identity == (ship ? front.expedition_ship : front.expedition_transport);
    int target = front.target;
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (board.city_industry && vis.empty() && board.countries.contains(country)) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    if (!ship && origin.terrain_id == 1 && front.expedition_ship &&
        targets_hostile_fleet(board, defs, country, front, vis, belief)) {
        // A troop transport approaching the same ship can occupy the only
        // tile from which its escort could fire. Stage just beyond the enemy
        // ship's reach, or disembark if a legal shore tile is available.
        const auto ev_fleet = query_epistemic_tile(board, defs, country, vis, belief, target);
        const int range = std::max(1, ev_fleet.max_range);
        const auto exposed = [&](int tile) {
            return board.tiles[tile].terrain_id == 1 && board.grid.distance(tile,target) <= range;
        };
        if (std::none_of(landings.begin(),landings.end(),exposed)) return {};
        int destination = source;
        for (int tile : landings) {
            if (exposed(tile)) continue;
            if (exposed(destination) || (board.tiles[destination].terrain_id == 1 && board.tiles[tile].terrain_id != 1))
                destination = tile;
        }
        return CoastalAssignment{target,destination};
    }
    if (!expedition) {
        int partner = -1, nearest = 9;
        for (int tile : formation_tiles(board, country)) {
            const auto& other = board.tiles[tile];
            if (tile == source || !other.unit) continue;
            const auto kind = defs.armies.at(other.unit->definition_index).category;
            if (ship ? (!other.unit->transported || kind == ArmyCategory::navy || kind == ArmyCategory::fort)
                     : kind != ArmyCategory::navy) continue;
            const int d = board.grid.distance(source,tile);
            if (d < nearest) { nearest = d; partner = tile; }
        }
        if (partner < 0) return {};
        target = landing_objective(board, country, ship ? partner : source, front, vis);
        if (target < 0 || board.grid.distance(source,target) > 18) return {};
    }
    // A ship holds a firing tile while the other unit moves ashore. The
    // occupying unit can enter the city itself after the garrison is gone.
    // Under fog, conservatively assume an unobserved hostile settlement may be garrisoned.
    const auto ev_tgt = query_epistemic_tile(board, defs, country, vis, belief, target);
    const bool occupied = board.city_industry
                              ? (ev_tgt.has_hostile_unit || (!ev_tgt.directly_visible && ev_tgt.unobserved_site_prior > 0))
                              : board.tiles[target].unit.has_value();
    const auto on_station = [&](int id) {
        const int range = board.grid.distance(id,target);
        const bool in_range = range >= army.minimum_range && range <= army.maximum_range;
        if (ship) return board.tiles[id].terrain_id == 1 && in_range;
        if (occupied) return board.tiles[id].terrain_id != 1 && in_range;
        return id == target;
    };
    if (on_station(source)) return CoastalAssignment{target,source};
    if (landings.size() <= 1) {
        // The transport can still fire after spending its move. Keep its
        // landing objective available when evaluating that remaining order.
        if (!ship && unit.transported && origin.terrain_id == 1)
            return CoastalAssignment{target,source};
        return {};
    }
    // Work backwards from every usable approach. Start each edge at its real
    // departure hex so coast restrictions use the same entry side as movement.
    const int radius = board.grid.distance(source,target) + (expedition ? 18 : 4);
    std::queue<int> frontier;
    std::vector<int> distance(board.tiles.size(),-1);
    const auto seed = [&](int tile) {
        const bool seen_unit = is_tile_directly_visible(board, vis, tile) && board.tiles[tile].unit.has_value();
        if (distance[tile] >= 0 || !board.tiles[tile].active || seen_unit || !on_station(tile)) return;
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
    const MovementQuery movement{country, true, -1, vis, MovementVisibilityMode::fog_mask_units};
    while (!frontier.empty() && distance[source] < 0) {
        const int here = frontier.front();
        frontier.pop();
        const auto neighbors = board.grid.neighbors(here);
        for (int edge = 0; edge < 6; ++edge) {
            const int next = neighbors[edge];
            if (next < 0 || distance[next] >= 0 || !board.tiles[next].active ||
                board.grid.distance(next,target) > radius) continue;
            if (ship && board.tiles[next].terrain_id != 1) continue;
            const bool next_seen_unit = is_tile_directly_visible(board, vis, next) && board.tiles[next].unit.has_value();
            if (next_seen_unit && next != source &&
                (!expedition || (uses_theater_diplomacy(board)
                    ? (!board.tiles[next].force_country() || !countries_allied(board, country, *board.tiles[next].force_country()))
                    : group_of(board,board.tiles[next]) != nation.relationship_group))) continue;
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
