#pragma once
// Host-only replay. Observe paid evaluations and query the old instruction
// only after the new decision has already been made.
#include "echo253.hpp"
#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_targets.hpp"
#include "rules/decision_observer.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
#include <array>
#include <map>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace observe262 {
using namespace ew4::rules;
using namespace ew4::rules::oep_detail;
using audit253::tick;
inline std::ofstream* stream=nullptr;

struct Item {
    int phase=0,at=-1,panic=0,zero=0,occupier=-1,bypass=0;
    int attack=-1,follow=0;
    bool operator==(const Item&)const =default;
};
struct Review {
    std::array<Item,kMaxClusterFriendly> branches{};
    OepEvaluationKey key{};
    std::array<std::array<int,6>,kMaxClusterFriendly> actual{};
    int rejects=0,score=0;

    void bind(const ClusterContext& ctx,const OepGenome& g) {
        key=evaluation_key(ctx,g,OepIdentity::simulation);
        // Spare reviews can replace an entry without changing its index.
        for(int slot=0;slot<ctx.initial_state.friendly_count;++slot){
            const auto& a=ctx.actions[slot][g.action_idx[slot]];
            actual[slot]={int(a.kind),a.landing_idx,a.target_idx,a.via_tile_idx,
                          int(a.requires_vacant_landing),int(a.surge_entry)};
        }
    }
    bool matches(const Review& other)const{
        return key==other.key && actual==other.actual;
    }
};

inline std::vector<Review> paid;
inline std::vector<LocalClusterState> outcomes;
inline int panic_attempts=0,zero_attempts=0,entered=0,dead=0,failures=0,local=0;
inline void start(){
    paid.clear();
    outcomes.clear();
    panic_attempts=zero_attempts=entered=dead=failures=local=0;
}
inline void count(Review v,const ClusterContext& ctx,const OepGenome& g,const Ply1SimMetrics& value,const LocalClusterState& settled){
    v.bind(ctx,g);
    v.score=value.score;
    v.rejects=value.illegal_wait_degrades;
    int failed=0;
    for(int slot=0;slot<ctx.initial_state.friendly_count;++slot) {
        auto& e=v.branches[slot];
        if(e.phase==1||e.phase==2||e.phase==3||e.phase==4)++failed;
        if(e.phase==5||e.phase==6||e.phase==4) {
            if(v.actual[slot][0]>=2) {
                ++entered;
                if(e.panic)++panic_attempts;
                if(e.zero)++zero_attempts;
            }
        }
        if(!e.phase && v.actual[slot][0])++dead;
        local+=v.actual[slot][0]!=0;
    }
    if(failed!=v.rejects)std::terminate();
    failures+=failed;
    paid.push_back(v);
    outcomes.push_back(settled);
}

struct Marker {
    int source,kind,landing,target;
    bool operator==(const Marker&)const=default;
};
struct Scheduled {
    Marker action;
    std::uint64_t defender;
    int planned;
};
inline std::map<std::uint64_t,std::vector<Scheduled>> proposed;
inline std::map<std::uint64_t,std::vector<Marker>> menu;
inline int owner=-1,period=-1;
inline void boundary(int actor,int round){
    menu.clear();
    if(owner!=actor || period!=round) {
        proposed.clear();
        owner=actor;
        period=round;
    }
}

inline void selected(const ClusterContext& ctx,const OepGenome& best,const CombatSnapshot& board,
                     std::span<const std::uint8_t> vis, const OepClusterDiagnostics& diag) {
    if(!stream)return;
    Review wanted;
    wanted.bind(ctx,best);
    const Review* witness=nullptr;
    int support=0;
    const LocalClusterState* state=nullptr;
    for(const auto& v:paid)if(v.matches(wanted)) {
        const auto& after=outcomes[static_cast<std::size_t>(&v-paid.data())];
        if(state && !(*state==after))throw std::logic_error("different states on the same key");
        state=&after;
        if(v.score!=best.ply1_score)throw std::logic_error("quoted changed score");
        if(witness && witness->branches!=v.branches) {
            for(int i=0;i<ctx.initial_state.friendly_count;++i) {
                auto a=witness->branches[i];
                auto b=v.branches[i];
                if(a==b)continue;
                *stream<<"J "<<tick<<' '<<i<<' '<<a.phase<<' '<<b.phase<<' '<<a.follow<<' '<<b.follow
                       <<' '<<a.attack<<' '<<b.attack<<' '<<a.occupier<<' '<<b.occupier<<'\n';
                if(a.follow<0)a.follow=0;
                if(b.follow<0)b.follow=0;
                if(a!=b)throw std::logic_error("aliased primary transitions");
            }
        }
        witness=&v;
        ++support;
    }
    if(!witness) throw std::logic_error("no paid shallow result");
    auto& out=*stream;
    out<<"N "<<tick<<' '<<paid.size()<<' '<<diag.total_ply1_evals<<' '<<diag.ply1_replays<<' '
       <<support<<' '<<witness->rejects<<' '<<local<<' '<<failures<<' '<<dead<<' '<<entered<<' '
       <<panic_attempts<<' '<<zero_attempts<<' '<<best.has_ply2<<' '<<best.has_ply3<<'\n';
    auto world=[&](int i){return i<0?-1:ctx.initial_state.tiles[i].world_tile;};
    for(int j=0;j<ctx.initial_state.friendly_count;++j){
        const int f=best.order[j];
        const int src=ctx.friendly_world_tiles[f];
        auto key=[&](int index){
            const auto& a=ctx.actions[f][index];
            return Marker{src,int(a.kind),world(a.landing_idx),world(a.target_idx)};
        };
        const auto& unit=*board.tiles[src].unit;
        auto& list=menu[unit.identity];
        for(int i=0;i<ctx.action_counts[f];++i)list.push_back(key(i));
        auto m=key(best.action_idx[f]);
        const auto& selected_action=ctx.actions[f][best.action_idx[f]];
        const auto& e=witness->branches[f];
        const auto visible_id=[&](int site)->std::uint64_t {
            return site>=0 && is_tile_directly_visible(board,vis,site) &&
                   board.tiles[site].unit ? board.tiles[site].unit->identity:0;
        };
        const auto target=visible_id(m.target);
        out<<"Y "<<tick<<' '<<f<<' '<<unit.identity<<' '<<e.phase<<' '<<world(e.at)<<' '
           <<e.panic<<' '<<e.zero<<' '<<e.occupier<<' '<<e.bypass<<' '<<e.attack<<' '<<e.follow<<' '
           <<selected_action.surge_entry<<' '<<visible_id(m.landing)<<' '<<target<<' '
           <<world(selected_action.via_tile_idx)<<'\n';
        if(m.kind)proposed[unit.identity].push_back({m,target,tick});
    }
}

inline void check(const CombatSnapshot& b,const CombatDefinitions& d,int seat,
                  const PlanObservation& obs,const std::optional<AiPlan>& next) {
    if(!stream||!next||next->source<0||next->source>=b.grid.tile_count()||
       !commands_unit(b,seat,next->source) || !b.tiles[next->source].unit)return;
    const auto& actor=*b.tiles[next->source].unit;
    const auto it=proposed.find(actor.identity);
    if(it==proposed.end())return;
    const bool primary=next->kind==AiPlanKind::move_or_wait||next->kind==AiPlanKind::move_attack||
                       next->kind==AiPlanKind::attack||next->kind==AiPlanKind::move_card;
    if(!primary)return;
    const auto vis=obs.visible;
    const auto authorized=[&](int t){
        return t>=0&&t<b.grid.tile_count()&&vis.size()==b.tiles.size()&&is_tile_directly_visible(b,vis,t);
    };
    const bool visible=authorized(next->source);
    std::optional<MovementSearch> route;
    std::optional<std::vector<int>> attacks;
    for(const auto& entry:it->second) {
        if(entry.planned>=tick)continue;
        const auto& m=entry.action;
        int gate=0;
        if(!visible)gate=1;
        else if(m.source!=next->source)gate=2;
        else if(actor.morale==-3)gate=3;
        int original=0;
        if(!gate && m.kind>=2){
            if(actor.movement<=0)gate=4;
            else if(!authorized(m.landing))gate=5;
            else if(b.tiles[m.landing].unit)gate=6;
            else {
                if(!route)route=query_movement(b,d,m.source,{seat,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
                if(std::ranges::find(route->destinations,m.landing)==route->destinations.end())gate=7;
            }
        }
        if(!gate && (m.kind==3 || m.kind==1)){
            if(actor.attack_blocked||actor.fort_cooldown>0)gate=8;
            else if(!authorized(m.target))gate=9;
            else if(!b.tiles[m.target].unit || !tile_hostile_to(b,seat,b.tiles[m.target]))gate=10;
            else {
                original=b.tiles[m.target].unit->identity==entry.defender?1:-1;
                if(m.kind==1){
                    if(!attacks)attacks=attack_targets(b,d,next->source,vis);
                    if(std::ranges::find(*attacks,m.target)==attacks->end())gate=11;
                } else if(!attack_range_allows(b,d,m.source,m.landing,m.target))gate=12;
                else gate=13; // all pre-move checks pass, post-move strike still contingent
            }
        }
        int present=-1;
        if(const auto found=menu.find(actor.identity);found!=menu.end())
            present=int(std::ranges::find(found->second,m)!=found->second.end());
        *stream<<"X "<<tick<<' '<<entry.planned<<' '<<actor.identity<<' '<<gate<<' '<<present<<' '<<original<<'\n';
    }
    *stream<<"Z "<<tick<<' '<<int(route.has_value())<<' '<<(route?route->nodes.size():0u)
           <<' '<<int(attacks.has_value())<<'\n';
    proposed.erase(it);
}

} // namespace observe262
