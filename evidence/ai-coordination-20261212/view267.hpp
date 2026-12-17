#pragma once

#include "observe266.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/theater_belief.hpp"

#include <array>
#include <cstdio>
#include <stdexcept>
#include <vector>

// Diagnostics only. Keep a second transcript on stderr, disjoint from
// the driver's command / RNG log. Public terrain, visible work only.
namespace audit267 {
using namespace ew4::rules;
inline bool apply=false;
inline int sequence=0;
inline bool active=false;
inline bool hit=false;
inline int steps=0;
inline int narrow=0;
inline int compares=0;

inline void begin() {
    active=true;
    hit=false;
    steps=0;
    narrow=0;
    compares=0;
    ++sequence;
}

inline void tiles(const CombatSnapshot& board,const CombatDefinitions& defs,
                  const std::vector<std::uint8_t>& visible,int seat,int start,int goal) {
    const auto plain=defs.terrain_movement.find(0);
    const int cost=plain!=defs.terrain_movement.end()&&plain->second>0 ? plain->second : 2;
    std::vector<int> layer;
    std::vector<bool> marked(board.tiles.size());
    const auto add=[&](int id) {
        if(id>=0&&id<board.grid.tile_count()&&!marked[id]) {
            marked[id]=true;
            layer.push_back(id);
        }
    };
    add(start);
    std::size_t lower=0;
    for(int j=0; j<9; ++j) {
        const auto bound=layer.size();
        for(auto idx=lower;idx<bound;++idx)
            for(int nb:board.grid.neighbors(layer[idx]))add(nb);
        lower=bound;
    }
    add(goal);
    for(int nb:board.grid.neighbors(goal))add(nb);
    std::fprintf(stderr,"G %d %d %d %d %d %zu\n",sequence,seat,start,goal,cost,layer.size());
    for(int id:layer) {
        const auto& t=board.tiles.at(id);
        const bool seen=is_tile_directly_visible(board,visible,id);
        const int visible_work=seen&&t.active&&t.terrain_id!=1&&t.installation&&t.country&&
                                countries_hostile(board,seat,*t.country) ? t.installation_durability : -1;
        const auto adj=board.grid.neighbors(id);
        std::fprintf(stderr,"D %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",id,
            board.grid.distance(id,goal),int(t.active),int(t.terrain_id==1),int(t.movement_cost),
            int(t.vegetation>0),int(t.river_edges),int(t.bridge_edges[0]|t.bridge_edges[1]|t.bridge_edges[2]),
            int(t.sea_blocked_edges),int(seen),visible_work,adj[0],adj[1],adj[2],adj[3],adj[4],adj[5]);
    }
}
} // namespace audit267
