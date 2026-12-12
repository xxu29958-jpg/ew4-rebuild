#include "rules/field_supply.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/city_simulation.hpp"
#include "rules/fortification_mechanics.hpp"
#include <algorithm>
#include <queue>
#include "rules/unit_turn.hpp"

namespace ew4::rules {
namespace {
bool supported(OrdnanceId item) {
    return std::find(field_equipment.begin(),field_equipment.end(),item) != field_equipment.end();
}
bool port(const CombatTileSnapshot& tile) {
    return tile.construction && tile.construction->type == 3;
}
bool passable(const CombatSnapshot& board, int group, int from, int to, int edge) {
    const auto& a = board.tiles[from];
    const auto& b = board.tiles[to];
    if (!b.active || (b.country && hostile(group,group_of(board,b)))) return false;
    const bool sea = b.terrain_id == 1, from_sea = a.terrain_id == 1;
    if (sea && (b.sea_blocked_edges & (1u<<((edge+3)%6)))) return false;
    if (from_sea && (a.sea_blocked_edges & (1u<<edge))) return false;
    if (sea != from_sea) {
        // The map stores harbours on water hexes; friendly ownership is required for transshipment.
        const auto& dock = sea ? b : a;
        return port(dock) && group_of(board,dock) == group;
    }
    return true;
}
bool passable_country(const CombatSnapshot& board, int country, int from, int to, int edge) {
    if (!uses_theater_diplomacy(board)) {
        return passable(board, board.countries.at(country).relationship_group, from, to, edge);
    }
    const auto& a = board.tiles[from];
    const auto& b = board.tiles[to];
    if (!b.active || (b.country && countries_hostile(board, country, *b.country))) return false;
    const bool sea = b.terrain_id == 1, from_sea = a.terrain_id == 1;
    if (sea && (b.sea_blocked_edges & (1u<<((edge+3)%6)))) return false;
    if (from_sea && (a.sea_blocked_edges & (1u<<edge))) return false;
    if (sea != from_sea) {
        const auto& dock = sea ? b : a;
        // Transit includes our own docks. The foreign relay predicate excludes
        // self to avoid counting a domestic workshop as an allied source.
        if constexpr (CandidateDecision::built)
            return port(dock) && dock.country && countries_can_pass(board, country, *dock.country);
        // Keep the archived ruleset reproducible until this correction is promoted.
        return port(dock) && dock.country && countries_share_supply_port(board, country, *dock.country);
    }
    return true;
}
// Search backwards from the unit so several warehouses compete by actual route length.
template<typename Source>
std::vector<int> delivery_path(const CombatSnapshot& board,int country,int target,Source source) {
    const int group = board.countries.at(country).relationship_group;
    std::vector<int> parent(board.tiles.size(),-1);
    std::queue<int> frontier;
    parent.at(target)=target;
    frontier.push(target);
    while (!frontier.empty()) {
        const int here = frontier.front();
        frontier.pop();
        if (source(here)) {
            std::vector<int> path{here};
            while (path.back()!=target) path.push_back(parent[path.back()]);
            return path;
        }
        const auto neighbors = board.grid.neighbors(here);
        for (int edge=0;edge<6;++edge) {
            const int next = neighbors[edge];
            if (next<0 || parent[next]>=0 || !passable(board,group,here,next,edge)) continue;
            parent[next]=here;
            frontier.push(next);
        }
    }
    return {};
}
}
bool fits_field_unit(OrdnanceId item, ArmyCategory category) {
    if (!supported(item)) return false;
    const auto domain = ordnance_spec(item).domain;
    return (domain==OrdnanceDomain::artillery && category==ArmyCategory::artillery) ||
           (domain==OrdnanceDomain::cavalry && category==ArmyCategory::cavalry) ||
           (domain==OrdnanceDomain::navy && category==ArmyCategory::navy) ||
           (domain==OrdnanceDomain::infantry && category==ArmyCategory::infantry);
}
bool can_develop(const CombatSnapshot& board, int country, int tile, ReformTrack track) {
    if (tile<0 || tile>=board.grid.tile_count() || static_cast<std::size_t>(track)>=reform_tracks.size()) return false;
    const auto& city=board.tiles[tile];
    if (board.city_industry && !computer_turn(board,country)) return false;
    if (!commands_site(board,country,tile) || !city.construction || city.construction->type!=0 || city.fire>0) return false;
    const auto& nation=board.countries.at(country);
    const int level=nation.reform_level(track);
    const auto cost=reform_cost(level+1);
    const auto funds = sector_funds(board,country,site_sector(board,tile));
    return level<maximum_reform_level && funds.money>=cost.money && funds.industry>=cost.industry;
}
bool develop_country(CombatSnapshot& board, int country, int tile, ReformTrack track) {
    if (!can_develop(board,country,tile,track)) return false;
    auto& nation=board.countries.at(country);
    const auto cost=reform_cost(nation.reform_level(track)+1);
    const auto before = nation.resources;
    nation.resources.money-=cost.money;
    nation.resources.industry-=cost.industry;
    book_sector_transaction(board,country,site_sector(board,tile),before);
    ++nation.reforms[static_cast<std::size_t>(track)];
    return true;
}
int field_industry_cost(const CombatCountrySnapshot& nation, OrdnanceId item) {
    const int percent=100-10*nation.reform_level(ReformTrack::ordnance_fort);
    return (ordnance_spec(item).cost_industry*percent+99)/100;
}
bool can_manufacture(const CombatSnapshot& board, int country, int tile, OrdnanceId item) {
    if (board.city_industry || !supported(item) || tile<0 || tile>=board.grid.tile_count()) return false;
    const auto& t=board.tiles[tile];
    const auto& spec=ordnance_spec(item);
    if (!commands_site(board,country,tile) || !t.construction || t.construction->level<spec.required_arsenal ||
        t.construction->type==4 || t.fire>0) return false;
    if (spec.domain==OrdnanceDomain::navy && !port(t)) return false;
    if (spec.domain!=OrdnanceDomain::navy && port(t)) return false;
    const auto it=board.depots.find(tile);
    if (it!=board.depots.end() && it->second.production!=OrdnanceId::none) return false;
    const auto funds=board.countries.at(country).resources;
    return funds.money>=spec.cost_money && funds.industry>=field_industry_cost(board.countries.at(country),item);
}
bool order_manufacture(CombatSnapshot& board,int country,int tile,OrdnanceId item,int round) {
    if (!can_manufacture(board,country,tile,item)) return false;
    const auto& spec=ordnance_spec(item);
    auto& depot=board.depots[tile];
    auto& funds=board.countries.at(country).resources;
    depot.production=item;
    depot.ready_round=round+spec.build_rounds;
    funds.money-=spec.cost_money;
    funds.industry-=field_industry_cost(board.countries.at(country),item);
    return true;
}
std::vector<int> find_supply_route(const CombatSnapshot& board, int country, int target, OrdnanceId item) {
    if (board.city_industry || !supported(item) || target<0 || target>=board.grid.tile_count() || board.tiles[target].country!=country)
        return {};
    const auto index=static_cast<std::size_t>(item);
    const auto has_stock=[&](int tile) {
        auto it=board.depots.find(tile);
        return it!=board.depots.end() && it->second.stock[index]>0 && board.tiles[tile].country==country;
    };
    if (std::none_of(board.depots.begin(),board.depots.end(),[&](const auto& d){return has_stock(d.first);}))
        return {};
    return delivery_path(board,country,target,has_stock);
}
bool dispatch_equipment(CombatSnapshot& board,const CombatDefinitions& defs,int country,int target,OrdnanceId item) {
    if (target<0 || target>=board.grid.tile_count()) return false;
    auto& unit=board.tiles[target].unit;
    if (!commands_unit(board,country,target) || unit->equipment!=OrdnanceId::none || !fits_field_unit(item,defs.armies.at(unit->definition_index).category))
        return false;
    for (const auto& cargo:board.consignments) if (cargo.recipient==unit->identity) return false;
    auto path=find_supply_route(board,country,target,item);
    if (path.empty()) return false;
    const int depot=path.front();
    if (path.size()==1) unit->equipment=item;
    else board.consignments.push_back({country,depot,target,unit->identity,item,std::move(path)});
    --board.depots.at(depot).stock[static_cast<int>(item)];
    return true;
}
int interrupted_link(const CombatSnapshot& board, const Consignment& cargo) {
    return interrupted_link(board, cargo, {});
}
int interrupted_link(const CombatSnapshot& board, const Consignment& cargo,
                     std::span<const std::uint8_t> visible) {
    if (!cargo.waiting_for_route) return -1;
    for (int tile : cargo.last_route) {
        const auto& cell = board.tiles.at(static_cast<std::size_t>(tile));
        if (board.city_industry && !visible.empty() &&
            (static_cast<std::size_t>(tile) >= visible.size() || visible[static_cast<std::size_t>(tile)] == 0)) {
            if ((cell.terrain_id != 1 || cell.construction) && cell.country && countries_hostile(board, cargo.country, *cell.country)) return tile;
        } else {
            if (tile_hostile_to(board, cargo.country, cell)) return tile;
        }
    }
    return -1;
}

void settle_theater_support(CombatSnapshot& board, const CombatDefinitions& defs, int country) {
    auto& nation = board.countries.at(country);
    // Bounded multi-source search. Distance and remaining workshop capacity belong to
    // this settlement only. No goods are created on capture or carried by the unit.
    constexpr int land_limit = theater_land_supply_limit;
    constexpr int sea_limit = theater_sea_supply_limit;
    std::vector<int> costs(board.tiles.size(), sea_limit + 1);
    std::vector<int> sources(board.tiles.size(), -1);
    std::vector<bool> screened(board.tiles.size());
    for (const auto& [enemy, opponent] : board.countries) {
        if (!countries_hostile(board, country, enemy)) continue;
        for (int id : formation_tiles(board, enemy)) {
            const auto& origin = board.tiles[id];
            if (!origin.unit || origin.unit->morale == -3 || origin.unit->fort_cooldown > 0 ||
                origin.unit->transported) continue;
            const auto& army = defs.armies.at(origin.unit->definition_index);
            const bool naval_blockader = origin.terrain_id == 1 && army.category == ArmyCategory::navy;
            if (!naval_blockader && (army.minimum_range > 1 || army.maximum_range < 1)) continue;
            for (int neighbor : board.grid.neighbors(id))
                if (neighbor >= 0 && (origin.terrain_id == 1) == (board.tiles[neighbor].terrain_id == 1))
                    screened[neighbor] = true;
        }
    }
    std::map<int,int> capacity;
    std::array<std::vector<int>, sea_limit + 1> layers;
    for (int id : nation.territory_order) {
        const auto& tile = board.tiles[id];
        if (!tile.construction || tile.construction->type >= 4 || tile.industry_disrupted || tile.fire > 0) continue;
        int cap = tile.construction->level;
        if (board.dynamic_battlefield) {
            if (tile.construction->durability < 30) continue; // Ruined hub cannot radiate theater supply.
            if (tile.construction->durability < 70) {
                cap = std::max(1, (cap * 65 + 50) / 100);
            } else if (tile.construction->prosperity >= 75 && tile.construction->level >= 3) {
                ++cap;
            }
        }
        costs[id] = 0;
        sources[id] = id;
        capacity[id] = cap;
        layers[0].push_back(id);
    }
    for (const auto& [other_country, ally] : board.countries) {
        if (other_country == country || !countries_share_supply_port(board, country, other_country)) continue;
        for (int id : ally.territory_order) {
            const auto& tile = board.tiles[id];
            if (!tile.construction || tile.construction->type >= 4 || tile.industry_disrupted || tile.fire > 0) continue;
            if (board.dynamic_battlefield && tile.construction->durability < 30) continue;
            if (costs[id] <= 1) continue;
            costs[id] = 1;
            sources[id] = -1;
            layers[1].push_back(id);
        }
    }
    for (int cost = 0; cost < sea_limit; ++cost) {
        for (int id : layers[cost]) {
            if (costs[id] != cost) continue;
            const auto neighbors = board.grid.neighbors(id);
            for (int edge = 0; edge < 6; ++edge) {
                const int to = neighbors[edge];
                if (to < 0 || !passable_country(board, country, id, to, edge)) continue;
                const auto& tile = board.tiles[to];
                if (tile.fire > 0 || (tile.country && !countries_can_pass(board, country, *tile.country))) continue;
                int next = cost + 1;
                int limit = sea_limit;
                if (tile.terrain_id == 1) {
                    next += screened[to] ? 3 : 0;
                } else {
                    limit = land_limit;
                    const int crossing = board.tiles[id].river_edges & (1u << edge);
                    const auto& bridges = board.tiles[id].bridge_edges;
                    const bool bridged = (bridges[0] | bridges[1] | bridges[2]) & (1u << edge);
                    const bool hostile_fort = board.dynamic_battlefield &&
                        is_trench_or_bunker(tile.installation) && tile.installation_durability >= 30 &&
                        tile.country && countries_hostile(board, country, *tile.country);
                    next += (crossing && !bridged) + (tile.terrain_id >= 2 && tile.terrain_id <= 6) +
                        (screened[to] ? 2 : 0) + (hostile_fort ? 2 : 0);
                }
                const bool prefer_own = next == costs[to] && sources[to] < 0 && sources[id] >= 0;
                if (next > limit || (!prefer_own && next >= costs[to])) continue;
                if (prefer_own) {
                    sources[to] = sources[id];
                } else {
                    costs[to] = next;
                    sources[to] = sources[id];
                    layers[next].push_back(to);
                }
            }
        }
    }
    for (int id : formation_tiles(board, country)) {
        auto& tile = board.tiles[id];
        if (!tile.unit) continue;
        auto& unit = *tile.unit;
        unit.industrial_replacements = 0;
        const int limit = tile.terrain_id == 1 ? sea_limit : land_limit;
        unit.supply_cost = costs[id] <= limit ? costs[id] : -1;
        unit.extended_sea_supply = tile.terrain_id == 1 && unit.supply_cost > land_limit;
        if (unit.supply_cost < 0) {
            unit.turns_isolated = std::min(unit.turns_isolated + 1, 4);
            continue;
        }
        unit.turns_isolated = 0;
        if (sources[id] < 0) continue;
        if (nation.morale_pressure || (!unit.recovery_requested && (unit.attack_blocked || unit.fort_cooldown > 0))) continue;
        // Units resting on a functioning facility retain the original station recovery.
        // Replacement from a workshop is for troops in the field and consumes its budget.
        if (!tile.industry_disrupted && construction_supply(tile,defs) > 0) continue;
        const int missing = unit.maximum_strength - unit.strength;
        auto& available = capacity.at(sources[id]);
        const auto funds = sector_funds(board,country,unit.command_sector);
        const int used = std::min({available, (missing + 2)/3, funds.industry});
        if (used <= 0) continue;
        const int before = unit.strength;
        restore_unit_strength(unit, std::min(used * 3, missing));
        unit.industrial_replacements = unit.strength - before;
        const auto before_spending = nation.resources;
        nation.resources.industry -= used;
        book_sector_transaction(board,country,unit.command_sector,before_spending);
        available -= used;
    }
}

void settle_field_supply(CombatSnapshot& board,const CombatDefinitions& defs,int country,int round) {
    for (auto& [id,depot]:board.depots) {
        if (depot.production==OrdnanceId::none || board.tiles[id].country!=country || round<depot.ready_round)
            continue;
        ++depot.stock[static_cast<int>(depot.production)];
        depot.production=OrdnanceId::none;
        depot.ready_round=0;
    }
    std::erase_if(board.consignments,[&](Consignment& cargo) {
        if (cargo.country!=country) return false;
        const auto unload=[&] { ++board.depots[cargo.tile].stock[static_cast<int>(cargo.item)]; return true; };
        // A captured convoy remains as equipment on that hex for its new controller.
        if (tile_hostile_to(board, country, board.tiles[cargo.tile])) return unload();
        int destination=-1;
        for (int id:board.countries.at(country).territory_order) {
            const auto& unit=board.tiles[id].unit;
            if (unit && unit->identity==cargo.recipient) { destination=id; break; }
        }
        if (destination<0) return unload();
        cargo.destination=destination;
        const auto route=delivery_path(board,country,destination,[&](int id){return id==cargo.tile;});
        cargo.waiting_for_route=route.empty();
        if (cargo.waiting_for_route) return false;
        std::size_t step=std::min<std::size_t>(route.size()-1,4);
        const int shipping=board.countries.at(country).reform_level(ReformTrack::navy_transport);
        for (int extra=0; extra<shipping && step+1<route.size(); ++extra) {
            if (board.tiles[route[step]].terrain_id!=1 || board.tiles[route[step+1]].terrain_id!=1) break;
            ++step;
        }
        cargo.tile=route[step];
        if (cargo.tile!=destination) {
            cargo.last_route.assign(route.begin()+step,route.end());
            return false;
        }
        auto& unit=*board.tiles[destination].unit;
        if (unit.equipment!=OrdnanceId::none || !fits_field_unit(cargo.item,defs.armies.at(unit.definition_index).category))
            return unload();
        unit.equipment=cargo.item;
        return true;
    });
}
} // namespace ew4::rules
