// Additional certificate for one short, visible menu. A complete prefix
// ends immediately before the mover. Suffix actions cannot affect it.
#include "rules/ai_oep_internal.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
#include <iostream>
#include <stdexcept>
namespace ew4::rules::oep_detail {
void check_prefix120(const ClusterContext& c,int actor,int index,int proposal,
                     std::span<const std::uint8_t> visible) {
    const auto& s=c.initial_state;
    const auto& offered=c.actions[actor][index];
    const int dst=offered.landing_idx, via=offered.via_tile_idx;
    const auto world=[&](int t){return t<0 ? -1 : s.tiles[t].world_tile;};
    const auto start=c.friendly_world_tiles[actor];
    const auto& board=*c.board;
    const auto access=query_movement(board,*c.defs,start,
        {c.country,true,-1,visible,MovementVisibilityMode::restrict_to_visible});
    std::cerr<<"LEGAL\t"<<start;
    bool available=false;
    for (const int t:access.destinations) if(t!=start && !board.tiles[t].unit) {
        std::cerr<<'\t'<<t;
        if(t==world(proposal))available=true;
    }
    std::cerr<<'\n';
    if(!available || !offered.requires_vacant_landing || dst<0 || via>=0 ||
       s.friendly_count>5 || s.tiles[dst].occupant_side!=2)
        throw std::logic_error("Requires a vacant offer with one occupied endpoint, at most five actors");
    const int enemy=s.tiles[dst].occupant_slot;
    std::cerr<<"CLEAR\t"<<start<<'\t'<<index<<'\t'<<world(dst)<<'\t'<<world(via)<<'\t'
             <<world(proposal)<<'\t'<<s.enemies[enemy].strength<<'\n';
    OepGenome g{};
    g.order.fill(-1);
    g.action_idx[actor]=static_cast<std::int8_t>(index);
    std::uint64_t total=0;
    int least=s.enemies[enemy].strength;
    const int n=s.friendly_count;
    int bound[5]{};
    for(int i=0;i<n;++i)if(i!=actor){
        bound[i]=int(c.action_counts[i])*std::max(1,int(c.blitz_counts[i]));
        std::cerr<<"MENU\t"<<c.friendly_world_tiles[i]<<'\t'<<int(c.action_counts[i])
                 <<'\t'<<int(c.blitz_counts[i])<<'\n';
    }
    const auto count=[&](auto&& self,unsigned used)->std::uint64_t {
        std::uint64_t value=1;
        for (int i=0;i<n;++i)if(!(used&(1u<<i)))
            value+=bound[i]*self(self,used|(1u<<i));
        return value;
    };
    const auto expected=count(count,1u<<actor);
    std::cerr<<"EXPECT\t"<<expected<<'\n';
    const auto walk=[&](auto&& self,unsigned used,int level)->void{
        // Negative slots are ignored by the original simulator.
        g.order[level]=static_cast<std::int8_t>(actor);
        LocalClusterState end{};
        (void)simulate_ply1_genome(c,g,end);
        ++total;
        if (!end.enemies[enemy].alive || end.enemies[enemy].strength<=0 ||
            end.friendlies[actor].tile_idx==dst) throw std::logic_error("Admission witness found");
        least=std::min(least,int(end.enemies[enemy].strength));
        for(int i=0;i<n;++i)if(!(used&(1u<<i))){
            g.order[level]=static_cast<std::int8_t>(i);
            for(int a=0;a<c.action_counts[i];++a){
                g.action_idx[i]=static_cast<std::int8_t>(a);
                for(int b=0;b<std::max(1,int(c.blitz_counts[i]));++b){
                    g.blitz_idx[i]=static_cast<std::int8_t>(b);
                    self(self,used|(1u<<i),level+1);
                }
            }
        }
        g.order[level]=-1;
    };
    walk(walk,1u<<actor,0);
    if(total!=expected)throw std::logic_error("Missing prefix");
    std::cerr<<"CENSUS\t"<<total<<'\t'<<least<<'\n';
}
}
