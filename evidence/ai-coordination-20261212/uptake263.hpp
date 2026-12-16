#pragma once
// Only compiled by the offline observer. The candidate never sees these records.
#include "receipt262.hpp"
#include <filesystem>
#include <tuple>
#include <optional>
#include <string>
#include <limits>
namespace uptake263 {
using namespace observe262;
namespace fs=std::filesystem;
using Key=std::tuple<int,int,int>;
using Rank=std::int64_t;
inline constexpr Rank none=std::numeric_limits<Rank>::min();
struct Quote {
    Rank rank=none;
    int immediate=0,response=0,future=0,risk=0,horizon=0;
};
struct Memory {
    Marker action;
    Key task;
    std::uint64_t defender=0;
    int step=0,phase=0;
};
struct Pricing {
    int offered=0,immediate=0,continued=0,ok=0,continued_ok=0,head=0,head_paid=0,leading=0;
    Rank high=none,any=none;
};
inline std::map<std::uint64_t,Memory> prior;
inline std::vector<Quote> extended;
inline int selected_index=-1;
inline int arm=0,caught=0,recorded=0,seat=-1,cycle=-1;
inline bool compared=false;
inline fs::path folder;
inline std::ofstream details,training;
struct Saved {
    std::uint64_t actor=0;
    Marker picked{},alt{};
    Rank value=none,price=none;
    int when=0,who=-1,round=0,bill=0,extensions=0,immediate=0,other=0;
    bool operator==(const Saved&)const=default;
};
inline Saved request{};

inline std::ostream& operator<<(std::ostream& out,const Marker& v) {
    return out<<v.source<<' '<<v.kind<<' '<<v.landing<<' '<<v.target;
}
inline std::istream& operator>>(std::istream& in,Marker& v){
    return in>>v.source>>v.kind>>v.landing>>v.target;
}

inline void init(const fs::path& path,int mode,const fs::path& goal){
    if(mode<0||mode>2||!fs::create_directory(path))throw std::runtime_error("fresh receipts required");
    folder=path;
    arm=mode;
    details.exceptions(std::ios::badbit|std::ios::failbit);
    training.exceptions(std::ios::badbit|std::ios::failbit);
    details.open(folder/"detail");
    training.open(folder/"paid");
    stream=&details;
    if(arm){
        std::ifstream f(goal);
        auto& w=request;
        if(!(f>>w.actor>>w.picked>>w.alt>>w.value>>w.price>>w.when>>w.who>>w.round>>w.bill
               >>w.extensions>>w.immediate>>w.other))throw std::logic_error("missing paid alternative");
    }
}
inline std::string name(int k){return k==1?"tie":"strict";}
inline void finish(){
    if(arm && !compared)throw std::logic_error("not a comparable cut");
    details.flush();
    training.flush();
}
inline void transfer(int current,int round,int step){
    tick=step;
    caught=0;
    if(arm && step>1)stream=nullptr;
    if(current!=seat || round!=cycle){
        prior.clear();
        seat=current;
        cycle=round;
    }
    observe262::boundary(current,round);
}
inline void start(){
    observe262::start();
    extended.clear();
    selected_index=-1;
}
inline void complete(const OepGenome& g,const LocalClusterState& s1){
    if(!stream)return;
    if(paid.empty() || extended.size()==paid.size() || !(s1==outcomes.back()) ||
            g.ply1_score!=paid.back().score)throw std::logic_error("no matching first stage");
    extended.resize(paid.size());
    extended.back()={g.rank_key,g.ply1_score,g.ply2_delta,g.ply3_gain,g.total_score,
                     int(g.has_ply2)+2*int(g.has_ply3)};
}
inline Marker marker(const ClusterContext& ctx,const Review& v,int f) {
    const auto world=[&](int i){return i<0?-1:ctx.initial_state.tiles[i].world_tile;};
    return {ctx.friendly_world_tiles[f],v.actual[f][0],world(v.actual[f][1]),world(v.actual[f][2])};
}
inline int first_live(const ClusterContext& ctx,const Review& v){
    for(auto code:v.key){
        if(!code)return -1;
        int f=(code>>8)-1;
        const auto& m=v.actual.at(f);
        if(m[5])continue;
        if(m[4] && m[1]>=0 && ctx.initial_state.tiles[m[1]].occupant_side!=0)continue;
        return f;
    }
    return -1;
}
inline std::uint64_t target_at(const CombatSnapshot& b,std::span<const std::uint8_t> vis,int tile){
    if(tile<0||!is_tile_directly_visible(b,vis,tile)||!b.tiles[tile].unit)return 0;
    return b.tiles[tile].unit->identity;
}
inline Key task(const FrontOrder* order){
    return order?Key{order->sector,int(order->mission),order->target}:Key{-1,-1,-1};
}
inline void spent(const CombatSnapshot& b,const std::optional<AiPlan>& plan) {
    if(!stream||!plan||plan->source<0||plan->source>=b.grid.tile_count()||!b.tiles[plan->source].unit)return;
    if(plan->kind==AiPlanKind::move_or_wait||plan->kind==AiPlanKind::move_attack||
       plan->kind==AiPlanKind::attack||plan->kind==AiPlanKind::move_card) {
        prior.erase(b.tiles[plan->source].unit->identity);
    }
}

inline Pricing check(const ClusterContext& ctx,int slot,const Marker& action) {
    Pricing out;
    const auto& current=menu.at(ctx.board->tiles[ctx.friendly_world_tiles[slot]].unit->identity);
    for(int i=0;i<int(current.size());++i)if(current[i]==action){
        ++out.offered;
    }
    for(std::size_t n=0;n<paid.size();++n){
        const auto& v=paid[n];
        if(marker(ctx,v,slot)!=action)continue;
        ++out.immediate;
        bool done=v.branches[slot].phase>=5;
        bool head=first_live(ctx,v)==slot;
        out.head+=head;
        out.ok+=done;
        if(extended[n].rank==none)continue;
        ++out.continued;
        out.continued_ok+=done;
        if(done)out.any=std::max(out.any,extended[n].rank);
        if(!head)continue;
        ++out.head_paid;
        if(done){
            ++out.leading;
            out.high=std::max(out.high,extended[n].rank);
        }
    }
    return out;
}

inline void frontier(const ClusterContext& ctx,const OepGenome& best) {
    if(!stream)return;
    extended.resize(paid.size());
    if(selected_index<0)throw std::logic_error("no paid winner");
    const auto& selected=paid.at(selected_index);
    int covered=0,matched=0,closed=0;
    Rank high=none,root=none;
    for(std::size_t n=0;n<paid.size();++n){
        const auto& value=extended[n];
        if(value.rank==none)continue;
        ++covered;
        high=std::max(high,value.rank);
        const auto& v=paid[n];
        const int head=first_live(ctx,v);
        if(head>=0&&v.branches[head].phase>=5)root=std::max(root,value.rank);
        if(value.rank==best.rank_key&&v.matches(selected))++matched;
        if(value.rank==best.rank_key&&outcomes[n]==outcomes[selected_index] &&
              value.immediate==best.ply1_score)++closed;
        if(arm==0)training<<"V "<<tick<<' '<<n<<' '<<head<<' '<<value.rank<<' '
             <<value.immediate<<' '<<value.response<<' '<<value.future<<' '<<value.risk<<' '<<value.horizon<<'\n';
    }
    training<<"P "<<tick<<' '<<cycle<<' '<<seat<<' '<<best.rank_key<<' '<<high<<' '<<root<<' '
            <<paid.size()<<' '<<covered<<' '<<matched<<' '<<closed<<' '<<selected_index<<'\n';
}

inline AiPlan issue(const ClusterContext& ctx,const OepGenome& best,const CombatSnapshot& b,
                    const CombatDefinitions& d,int actor,const FrontOrder* order,std::span<const std::uint8_t> vis,
                    int slot,const AiPlan& picked){
    if(!stream)return picked;
    const auto& chosen=paid.at(selected_index);
    const bool idle=picked.kind==AiPlanKind::move_or_wait && picked.source==picked.intermediate;
    const Marker m=idle?Marker{picked.source,0,picked.source,-1}:marker(ctx,chosen,slot);
    const auto uid=b.tiles[m.source].unit->identity;
    const auto key=task(order);
    const auto [front,mission,site]=key;
    const auto old=prior.find(uid);
    const bool repeat=old!=prior.end();
    const bool fresh=!arm||tick!=1;
    const Memory previous=fresh?(repeat?old->second:Memory{}):Memory{request.alt,key,0,request.when,5};
    const bool comparable=(!fresh||repeat)&&previous.action.kind>0&&previous.phase>=5;
    const bool same=previous.action==m;
    const bool addresses=comparable&&key==previous.task&&m.source==previous.action.source &&
         (!fresh || previous.defender==target_at(b,vis,previous.action.target));
    AiPlan result=picked;
    if(comparable){
        const auto& a=previous.action;
        const auto q=check(ctx,slot,a);
        std::optional<AiPlan> legal;
        int tested=0;
        if(!same && addresses && q.offered>0){
            for(int j=0;j<ctx.action_counts[slot];++j){
                if(menu.at(uid)[j]!=a)continue;
                ++tested;
                legal=action_to_live_plan(ctx,b,d,actor,vis,slot,ctx.actions[slot][j]);
                if(legal)break;
            }
        }
        int tag=0;
        if(!same && addresses && legal && m.kind!=0 && q.leading>0 && ctx.surge.entry_action<0 &&
            legal->source==m.source && !picked.new_front && !legal->new_front){
            tag=q.high==best.rank_key?1:q.high<best.rank_key?2:3;
        }
        training<<"L "<<tick<<' '<<previous.step<<' '<<uid<<' '<<slot<<' '<<front<<' '<<mission<<' '<<site<<' '
                <<a<<' '<<m<<' '<<same<<' '<<addresses<<' '<<q.offered<<' '<<q.immediate<<' '<<q.ok<<' '
                <<q.continued<<' '<<q.continued_ok<<' '<<q.head<<' '<<q.head_paid<<' '<<q.leading<<' '
                <<q.high<<' '<<q.any<<' '<<tested<<' '<<bool(legal)<<' '<<tag<<'\n';
        if(arm==0){
            for(std::size_t j=0;j<paid.size();++j){
                const auto& r=paid[j];
                if(marker(ctx,r,slot)!=a)continue;
                training<<"A "<<tick<<' '<<j<<' '<<r.branches[slot].phase<<' '<<first_live(ctx,r)<<'\n';
            }
        }
        if(tag==1||tag==2){
            const int number=int(std::count_if(extended.begin(),extended.end(),[](auto& v){return v.rank!=none;}));
            const Saved offer{uid,m,a,best.rank_key,q.high,previous.step,seat,cycle,int(paid.size()),
                              number,q.immediate,q.continued};
            if(arm==0 && !(recorded&tag)){
                caught=tag;
                recorded|=tag;
                request=offer;
                std::ofstream out;
                out.exceptions(std::ios::failbit|std::ios::badbit);
                out.open(folder/(name(tag)+".txt"));
                out<<offer.actor<<' '<<m<<' '<<a<<' '<<offer.value<<' '<<offer.price<<' '
                   <<offer.when<<' '<<offer.who<<' '<<offer.round<<' '<<offer.bill<<' '
                   <<offer.extensions<<' '<<offer.immediate<<' '<<offer.other<<'\n';
                out.close();
                training<<"D "<<tick<<' '<<tag<<'\n';
            }else if(arm && tick==1){
                if(offer!=request)throw std::logic_error("different fresh comparison");
                compared=true;
                // A single offline intervention among decisions already priced
                // at this exact state. No admission or further search.
                if(arm==2)result=*legal;
            }
        }
    }
    if(!arm){
        for(int i=0;i<ctx.initial_state.friendly_count;++i){
            const auto act=i==slot?m:marker(ctx,chosen,i);
            const auto other=b.tiles[act.source].unit->identity;
            const auto& e=chosen.branches[i];
            prior[other]={act,key,target_at(b,vis,act.target),tick,e.phase};
            training<<"I "<<tick<<' '<<other<<' '<<act<<' '<<e.phase<<' '<<front<<' '<<mission<<' '<<site<<' '
                    <<int(other==uid)<<' '<<prior[other].defender<<'\n';
        }
    }
    return result;
}
} // namespace uptake263
