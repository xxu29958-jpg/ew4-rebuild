#include <cstring>
#include <sstream>
#include <iostream>
#include <memory>

namespace ew4::rules::oep_detail {
struct SlotWitness {
    const ClusterContext& ctx;
    std::vector<std::unique_ptr<LocalClusterState>> paid;
    int original=0;
    int initial=0;
    bool mid=false;
    explicit SlotWitness(const ClusterContext& c):ctx(c){std::cerr<<"begin\n";}
    void log(char phase,const OepGenome& g, const LocalClusterState* s=nullptr) {
        int identity=-1;
        if(s){
            static_assert(std::is_trivially_copyable_v<LocalClusterState>);
            identity=0;
            while(identity<int(paid.size())&&std::memcmp(s,paid[identity].get(),sizeof *s))++identity;
            if(identity==int(paid.size()))paid.push_back(std::make_unique<LocalClusterState>(*s));
        }
        std::ostringstream seq;
        for(int k=0;k<ctx.initial_state.friendly_count;++k){
            const int f=g.order[k];
            const int from=ctx.friendly_world_tiles[f];
            const auto& a=ctx.actions[f][g.action_idx[f]];
            const auto& z=ctx.blitz_options[f][g.blitz_idx[f]];
            const auto world=[&](int idx){return idx<0?-1:ctx.initial_state.tiles[idx].world_tile;};
            if(a.kind==OepActionKind::wait)continue;
            const bool used=g.blitz_idx[f]>0&&blitz_can_change_rollout(a,z,ctx.initial_state.friendlies[f].tile_idx);
            seq<<from<<','<<int(a.kind)<<','<<world(a.landing_idx)<<','<<world(a.target_idx)<<','
               <<(used?int(z.kind):0)<<','<<(used?world(z.dest_idx):-1)<<'|';
        }
        std::cerr<<phase<<'\t'<<identity<<'\t'<<g.ply1_score<<'\t'<<g.ply2_delta<<'\t'<<g.ply3_gain
                 <<'\t'<<g.rank_key<<'\t'<<seq.str()<<'\n';
    }
};
}
