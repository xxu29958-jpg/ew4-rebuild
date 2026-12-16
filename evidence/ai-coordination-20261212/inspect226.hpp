#pragma once
#include "rules/ai_oep_internal.hpp"
#include <iostream>

namespace evidence226 {
inline thread_local int tick = 0;
template<class... A> void row(const char* tag, const A&... cells) {
    if (!tick) return;
    std::cerr << "v226\t" << tick << '\t' << tag;
    ((std::cerr << '\t' << cells), ...);
    std::cerr << '\n';
}
using namespace ew4::rules::oep_detail;
inline int map(const ClusterContext& ctx, int i) {
    return i<0 ? -1 : ctx.initial_state.tiles[i].world_tile;
}
inline void score(const ClusterContext& c, const OepGenome& g, const char* stage,
                  const OepAction* changed = nullptr, int actor = -1) {
    if (!tick) return;
    const auto& action = actor==0 ? *changed : c.actions[0][g.action_idx[0]];
    std::cerr<<"v226\t"<<tick<<"\tE\t"<<stage<<'\t'<<g.signature<<'\t'<<int(g.action_idx[0])
        <<'\t'<<int(action.kind)<<'\t'<<map(c,action.landing_idx)<<'\t'<<map(c,action.target_idx)
        <<'\t'<<g.ply1_score<<'\t'<<g.ply2_delta<<'\t'<<g.ply3_gain<<'\t'<<g.total_score
        <<'\t'<<g.has_ply2<<'\t'<<g.has_ply3<<'\t'<<g.potential_delta<<'\t'<<g.rank_key;
    for (int j=0;j<c.initial_state.friendly_count;++j){
        const int f=g.order[j];
        const auto& a=actor==f?*changed:c.actions[f][g.action_idx[f]];
        std::cerr<<'\t'<<f<<','<<int(g.action_idx[f])<<','<<int(g.blitz_idx[f])<<','<<int(a.kind)
            <<','<<map(c,a.landing_idx)<<','<<map(c,a.target_idx);
    }
    std::cerr<<'\n';
}
inline void portfolio(const ClusterContext& c, const char* stage) {
    if (!tick) return;
    for (int u=0;u<c.initial_state.friendly_count;++u){
        const auto& x=c.initial_state.friendlies[u];
        const int start=map(c,x.start_tile_idx);
        row("U",stage,u,start,int(c.friendly_tiers[u]),int(c.action_counts[u]),
            int(c.blitz_counts[u]),int(x.is_garrison_reserved),int(c.friendly_can_move[u]),int(c.friendly_can_wait[u]));
        for (int j=0;j<c.action_counts[u];++j){
            const auto& a=c.actions[u][j];
            row("A",stage,u,j,int(a.kind),map(c,a.landing_idx),map(c,a.target_idx),
                a.requires_vacant_landing,a.is_retreat,a.is_objective_capture,a.prior_score,
                a.is_filler,a.is_city_relief,a.surge_entry);
        }
    }
}
} // namespace evidence226
