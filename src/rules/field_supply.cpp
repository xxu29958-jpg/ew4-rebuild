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
    const auto funds=board.countries.at(country).resources;
    return funds.money>=spec.cost_money && funds.industry>=spec.cost_industry;
}
bool order_manufacture(CombatSnapshot& board,int country,int tile,OrdnanceId item,int round) {
    if (!can_manufacture(board,country,tile,item)) return false;
    const auto& spec=ordnance_spec(item);
    auto& depot=board.depots[tile];
    auto& funds=board.countries.at(country).resources;
    depot.production=item;
    depot.ready_round=round+spec.build_rounds;
    funds.money-=spec.cost_money;
    funds.industry-=spec.cost_industry;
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
    const auto path=find_supply_route(board,country,target,item);
    if (path.empty()) return false;
    if (path.size()==1) unit->equipment=item;
    else board.consignments.push_back({country,path.front(),target,unit->identity,item});
    --board.depots.at(path.front()).stock[static_cast<int>(item)];
    return true;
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
        if (route.empty()) return false;
        cargo.tile=route[std::min<std::size_t>(route.size()-1,4)];
        if (cargo.tile!=destination) return false;
        auto& unit=*board.tiles[destination].unit;
        if (unit.equipment!=OrdnanceId::none || !fits_field_unit(cargo.item,defs.armies.at(unit.definition_index).category))
            return unload();
        unit.equipment=cargo.item;
        return true;
    });
}
} // namespace ew4::rules
