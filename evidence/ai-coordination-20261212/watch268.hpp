#pragma once
#include "observe266.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/theater_belief.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <span>
#include <vector>

// Read-only diagnostics. A report becoming available to a planning call
// does not mean that this call used the report in a comparison.
namespace audit268 {
using namespace ew4::rules;
inline int tick{}, owner=-1;
inline std::vector<std::uint8_t> offered;
inline bool opened=false;

inline void start(int who,const std::string& name){
    tick=0;
    owner=who;
    offered.clear();
    opened=false;
    std::fprintf(stderr,"@ %s %d\n",name.c_str(),owner);
}

inline void sight(char stage,const CombatSnapshot& b,int who,std::span<const std::uint8_t> v){
    if(who!=owner || v.size()!=b.tiles.size())throw std::logic_error("view mismatch");
    if(stage=='N'){
        if(opened)throw std::logic_error("extra root");
        opened=true;
        offered.assign(v.size(),0);
    }
    if(!opened)return;
    struct Counts {
        int visible=0,added=0,hostile=0;
    };
    std::map<int,Counts> counts;
    int total=0;
    for(int i=0;i<b.grid.tile_count();++i){
        if(!is_tile_directly_visible(b,v,i))continue;
        auto& dst=counts[site_sector(b,i)];
        ++dst.visible;
        ++total;
        if(offered[i])continue;
        offered[i]=1;
        ++dst.added;
        const auto& cell=b.tiles[i];
        const auto occupant=cell.force_country();
        if(cell.unit&&occupant&&countries_hostile(b,owner,*occupant))++dst.hostile;
    }
    std::fprintf(stderr,"%c %d %d %d %zu",stage,tick,owner,total,counts.size());
    for(auto& [sec,k]:counts)std::fprintf(stderr," %d %d %d %d",sec,k.visible,k.added,k.hostile);
    std::fputc('\n',stderr);
}
} // namespace audit268
