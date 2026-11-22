#include "rules/field_supply.hpp"
#include "rules/ai_allegiance.hpp"
#include <algorithm>
#include <queue>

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
ReformCost development_quote(const CombatSnapshot& board,int country,int city,ReformTrack track) {
    const int level=board.countries.at(country).reform_level(track)+1;
    auto cost=reform_cost(level);
    if (level<2) return cost;
    // An established reform can draw on a neighbouring domestic supplier.
    // The city substitutes local industrial capacity for cash. An inland city
    // without the matching facility can still commission it at the usual price.
    constexpr std::array suppliers{2,1,3,4}; // stables, arsenal, port, farm
    const int supplier=suppliers.at(static_cast<std::size_t>(track));
    for (int id : board.grid.neighbors(city)) {
        if (id<0) continue;
        const auto& site=board.tiles[id];
        if (site.country!=country || !site.construction || site.construction->type!=supplier || site.fire>0) continue;
        cost.money-=15*level;
        cost.industry+=5*level;
        break;
    }
    return cost;
}
bool can_develop(const CombatSnapshot& board, int country, int tile, ReformTrack track) {
    if (tile<0 || tile>=board.grid.tile_count() || static_cast<std::size_t>(track)>=reform_tracks.size()) return false;
    const auto& city=board.tiles[tile];
    if (city.country!=country || !city.construction || city.construction->type!=0 || city.fire>0) return false;
    const auto& nation=board.countries.at(country);
    const int level=nation.reform_level(track);
    const auto cost=development_quote(board,country,tile,track);
    return level<maximum_reform_level && nation.resources.money>=cost.money && nation.resources.industry>=cost.industry;
}
bool develop_country(CombatSnapshot& board, int country, int tile, ReformTrack track) {
    if (!can_develop(board,country,tile,track)) return false;
    auto& nation=board.countries.at(country);
    const auto cost=development_quote(board,country,tile,track);
    nation.resources.money-=cost.money;
    nation.resources.industry-=cost.industry;
    ++nation.reforms[static_cast<std::size_t>(track)];
    return true;
}
int field_industry_cost(const CombatCountrySnapshot& nation, OrdnanceId item) {
    const int percent=100-10*nation.reform_level(ReformTrack::ordnance_fort);
    return (ordnance_spec(item).cost_industry*percent+99)/100;
}
bool can_manufacture(const CombatSnapshot& board, int country, int tile, OrdnanceId item) {
    if (!supported(item) || tile<0 || tile>=board.grid.tile_count()) return false;
    const auto& t=board.tiles[tile];
    const auto& spec=ordnance_spec(item);
    if (t.country!=country || !t.construction || t.construction->level<spec.required_arsenal ||
        t.construction->type==4 || t.fire>0) return false;
    if (spec.domain==OrdnanceDomain::navy && !port(t)) return false;
    if (spec.domain!=OrdnanceDomain::navy && port(t)) return false;
    const auto it=board.depots.find(tile);
    if (it!=board.depots.end() && it->second.production!=OrdnanceId::none) return false;
    const auto& nation=board.countries.at(country);
    return nation.reform_level(ReformTrack::ordnance_fort)>=spec.required_reform_lvl &&
        nation.resources.money>=spec.cost_money && nation.resources.industry>=field_industry_cost(nation,item);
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
    if (!supported(item) || target<0 || target>=board.grid.tile_count() || board.tiles[target].country!=country)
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
    if (!unit || unit->equipment!=OrdnanceId::none || !fits_field_unit(item,defs.armies.at(unit->definition_index).category))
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
    if (!cargo.waiting_for_route) return -1;
    const int group = board.countries.at(cargo.country).relationship_group;
    for (int tile : cargo.last_route) {
        if (hostile(group,group_of(board,board.tiles.at(tile)))) return tile;
    }
    return -1;
}

void settle_field_supply(CombatSnapshot& board,const CombatDefinitions& defs,int country,int round) {
    for (auto& [id,depot]:board.depots) {
        if (depot.production==OrdnanceId::none || board.tiles[id].country!=country || round<depot.ready_round)
            continue;
        ++depot.stock[static_cast<int>(depot.production)];
        depot.production=OrdnanceId::none;
        depot.ready_round=0;
    }
    const int group=board.countries.at(country).relationship_group;
    std::erase_if(board.consignments,[&](Consignment& cargo) {
        if (cargo.country!=country) return false;
        const auto unload=[&] { ++board.depots[cargo.tile].stock[static_cast<int>(cargo.item)]; return true; };
        // A captured convoy remains as equipment on that hex for its new controller.
        if (hostile(group,group_of(board,board.tiles[cargo.tile]))) return unload();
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
