// Offline observer. Neither the full board nor the oracle is returned to OEP.
// The reference board is the represented end of ply 1; unrepresented
// intermediate territory changes, other moves and production are frozen.
#include "rules/field_supply.hpp"
#include "rules/territory.hpp"
#include "rules/supply_travel.hpp"
#include <chrono>
#include <queue>

namespace audit231 {
using namespace ew4::rules;
using namespace ew4::rules::oep_detail;

inline void require(bool ok) { if (!ok) throw std::logic_error("invalid conditional supply"); }

inline CombatSnapshot materialize(const ClusterContext& ctx, const LocalClusterState& st) {
    auto b=*ctx.board;
    auto site=[&](int j){return st.tiles.at(j).world_tile;};
    auto clear=[&](const SimUnit& u) {
        const int id=site(u.start_tile_idx);
        auto& t=b.tiles.at(id);
        require(bool(t.unit));
        const bool open=t.terrain_id==1 && !t.construction && !t.guest_country;
        t.unit.reset();
        set_guest_country(b,id,{});
        if(open) change_territory_owner(b,id,{});
    };
    for(int i=0;i<st.friendly_count;++i) clear(st.friendlies[i]);
    for(int i=0;i<st.enemy_count;++i) clear(st.enemies[i]);
    for(int i=0;i<st.tile_count;++i) {
        const auto& t=st.tiles[i];
        auto& cell=b.tiles.at(t.world_tile);
        if(t.owner_side==1 && ctx.initial_state.tiles[i].owner_side!=1)
            change_territory_owner(b,t.world_tile,ctx.country);
        if(cell.construction && ctx.observed[i])
            cell.construction->durability=t.construction_durability;
    }
    auto place=[&](const SimUnit& u) {
        if(!u.alive)return;
        const auto& origin=ctx.board->tiles.at(site(u.start_tile_idx));
        const int id=site(u.tile_idx);
        auto& t=b.tiles.at(id);
        require(!t.unit);
        const auto country=origin.force_country().value();
        if(t.country!=country && can_claim_territory(b,country,t)) change_territory_owner(b,id,country);
        t.unit=origin.unit;
        if(t.country!=country) set_guest_country(b,id,country);
        t.unit->strength=u.strength;
        t.unit->morale=u.morale;
        t.unit->fort_cooldown=u.fort_cooldown;
        t.unit->movement=u.movement;
        t.unit->attack_blocked=u.attack_blocked;
        t.unit->transported=u.transported;
    };
    for(int i=0;i<st.friendly_count;++i)place(st.friendlies[i]);
    for(int i=0;i<st.enemy_count;++i)place(st.enemies[i]);
    validate_territory_order(b);
    return b;
}

// Independent forward search. Construct the optimistic network in world
// coordinates from occupants, without the production masks, buckets or slots.
inline std::vector<int> forward(const ClusterContext& ctx, const LocalClusterState& st) {
    const auto& b=*ctx.board;
    std::vector<int> d(b.tiles.size(),1000);
    std::vector<bool> seen(d.size()),blocked(d.size()),screen(d.size());
    for(int i=0;i<st.tile_count;++i) {
        const auto& t=st.tiles[i];
        if(!ctx.observed[i])continue;
        const int id=t.world_tile;
        seen[id]=true;
        blocked[id]=b.tiles[id].fire>0;
        if(t.occupant_side!=2) continue;
        const auto& u=st.enemies.at(t.occupant_slot);
        if(!u.alive) continue;
        if(t.owner_side==2)blocked[id]=true;
        const bool sea=t.terrain_id==1;
        const auto& army=ctx.defs->armies.at(b.tiles[id].unit.value().definition_index);
        if(u.transported || u.morale==-3 || u.fort_cooldown>0 ||
           (!(sea && army.category==ArmyCategory::navy) && (army.minimum_range>1 || army.maximum_range<1)))continue;
        for(int j:b.grid.neighbors(id))if(j>=0 && (b.tiles[j].terrain_id==1)==sea)screen[j]=true;
    }
    using Item=std::pair<int,int>;
    std::priority_queue<Item,std::vector<Item>,std::greater<Item>> q;
    for(int i=0;i<b.grid.tile_count();++i) {
        const auto& t=b.tiles[i];
        if(!t.construction||t.construction->type>=4||!t.country)continue;
        if(seen[i] && (t.fire>0||t.industry_disrupted||(b.dynamic_battlefield && t.construction->durability<30)))continue;
        if(*t.country==ctx.country)d[i]=0;
        else if(countries_share_supply_port(b,ctx.country,*t.country))d[i]=1;
        else continue;
        q.emplace(d[i],i);
    }
    while(!q.empty()){
        auto [time,u]=q.top();q.pop();
        if(time!=d[u])continue;
        const auto& a=b.tiles[u];
        const auto list=b.grid.neighbors(u);
        for(int e=0;e<6;++e) {
            const int v=list[e];
            if(v<0||blocked[v])continue;
            const auto& t=b.tiles[v];
            const bool sea=t.terrain_id==1, from=a.terrain_id==1;
            if(!t.active||(from && (a.sea_blocked_edges & (1<<e)))||
               (sea && (t.sea_blocked_edges & (1<<((e+3)%6)))))continue;
            const auto& port=sea?t:a;
            if(sea!=from && (!port.construction || port.construction->type!=3))continue;
            const bool bridge=((a.bridge_edges[0]|a.bridge_edges[1]|a.bridge_edges[2])&(1<<e))!=0;
            const int step=sea ? 1+3*screen[v] : 1+2*screen[v]+(t.terrain_id>=2 && t.terrain_id<=6)+
                    (!bridge && (a.river_edges&(1<<e)));
            if(time+step>(sea?16:8)||time+step>=d[v])continue;
            d[v]=time+step;
            q.emplace(d[v],v);
        }
    }
    return d;
}

inline void audit(const ClusterContext& ctx,const LocalClusterState& s1,const LocalClusterState& projected,
                  long long elapsed) {
    if(!ctx.theater_rollout)return;
    bool needed=false;
    for(int f=0;f<s1.friendly_count;++f) {
        const auto& u=s1.friendlies[f];
        needed|=u.alive && u.isolated_reset>=0 && u.max_movement!=u.isolated_reset;
    }
    audit227::row("cost231",int(needed),elapsed,sizeof(SupplyMemo),sizeof(LocalClusterState));
    if(!needed) {require(s1==projected);return;}
    LocalClusterState other{};
    prepare_opponent_state(ctx,s1,other,nullptr);
    require(other==projected);
    const auto start=std::chrono::steady_clock::now();
    auto costs=forward(ctx,s1);
    const auto spent=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start);
    auto b=materialize(ctx,s1);
    settle_theater_support(b,*ctx.defs,ctx.country);
    auto expected=s1;
    int n=0;
    for(int f=0;f<s1.friendly_count;++f) {
        const auto& u=s1.friendlies[f];
        if(!u.alive || u.isolated_reset<0 || u.max_movement==u.isolated_reset)continue;
        ++n;
        const int id=s1.tiles[u.tile_idx].world_tile;
        const auto& tile=b.tiles.at(id);
        const auto& real=tile.unit.value();
        const int restored=refreshed_movement(real,*ctx.defs);
        const bool possible=costs[id]<1000;
        if(!possible)expected.friendlies[f].max_movement=u.isolated_reset;
        const auto& forecast=projected.friendlies[f];
        audit227::row("condition231",f,real.identity,id,int(u.movement),int(u.turns_isolated),int(u.max_movement),
                      int(u.isolated_reset),possible?costs[id]:-1,real.supply_cost,real.turns_isolated,
                      int(forecast.max_movement),restored,int(f>=ctx.initial_state.friendly_count));
        require(possible || (real.supply_cost<0 && restored==forecast.max_movement));
        require(real.supply_cost<0 || (costs[id]<=real.supply_cost && restored==u.max_movement));
    }
    require(projected==expected);
    audit227::row("forward231",n,spent.count());
}
} // namespace audit231
