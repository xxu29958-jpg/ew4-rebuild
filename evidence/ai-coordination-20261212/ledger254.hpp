#pragma once
#include "rules/theater_forward_internal.hpp"
#include <bit>
#include <iomanip>
#include <iostream>
#include <map>
#include <vector>

// Read public site classification only. Never feed observations back into search.
namespace tap254 {
using namespace ew4::rules;
using namespace ew4::rules::theater_search;
inline const CombatSnapshot* facts=nullptr;
inline int calls=0,eligible=0;
inline bool opening=false;
struct Entry {int sector,index,face;float chance;};
inline void observe(const AbstractTheaterWorld& world,double score) {
    ++calls;
    if (!facts) throw std::runtime_error("No input");
    std::map<int,std::vector<Entry>> groups,guards;
    for (const auto& s:world.sectors) {
        if (s.player_owned) continue;
        for (int k=0;k<std::clamp(s.subfront_count,1,2);++k) {
            const auto& f=s.sim_subfronts[k];
            if(f.state.key_city_tile>=0)
                guards[f.state.key_city_tile].push_back({s.sector,k,f.state.key_city_value,f.p_front_hold});
            if(f.mission!=FrontMission::advance || f.state.target_tile<0 || !(f.p_siege_capture>0))continue;
            groups[f.state.target_tile].push_back({s.sector,k,52+f.state.attack_target_value,f.p_siege_capture});
            ++eligible;
        }
    }
    for(int mode:{0,1}) {
        for(const auto& [tile,claims]:mode?guards:groups) {
            if(claims.size()<2)continue;
            const auto& cell=facts->tiles.at(tile);
            const bool place=cell.construction && cell.construction->type!=4;
            std::cout<<"G "<<calls<<' '<<opening<<' '<<std::bit_cast<std::uint64_t>(score)
                     <<' '<<mode<<' '<<tile<<' '<<place<<' '<<claims.size();
            for(const auto& t:claims) {
                std::cout<<' '<<t.sector<<' '<<t.index<<' '<<t.face<<' '<<std::bit_cast<std::uint32_t>(t.chance);
            }
            std::cout<<'\n';
        }
    }
}
}
