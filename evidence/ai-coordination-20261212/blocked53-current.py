# Path to fresh .cpp and current ai_oep_tactics.cpp. Observe, never alter admission.
from pathlib import Path
import sys
dst,src=map(Path,sys.argv[1:])
s=src.read_text(encoding='utf8')
def before(mark,t):
 global s
 assert s.count(mark)==1,mark
 s=s.replace(mark,t+'\n'+mark)
before('namespace ew4::rules {','#include <iostream>\n#include <string>\nint mode52=0,calls52=0;\nstd::string case52;')
before('    const auto reuse_deep =',r'''
    const auto record53=[&](const OepGenome& g,char stage) {
        auto key=evaluation_key(ctx,g,action_identity);
        int dropped=0;
        bool prefix=true;
        for(int j=0;j<n_units && prefix;++j){
            const int u=g.order[j];
            const auto& a=ctx.actions[u][g.action_idx[u]];
            if(a.kind==OepActionKind::wait)continue;
            if((a.kind==OepActionKind::move_only || a.kind==OepActionKind::move_attack) &&
               !a.surge_entry && a.requires_vacant_landing && a.landing_idx>=0 &&
               a.landing_idx!=ctx.initial_state.friendlies[u].tile_idx &&
               ctx.initial_state.tiles[a.landing_idx].occupant_side!=0)++dropped;
            else prefix=false;
        }
        const auto reply=evaluation_key(ctx,g,OepIdentity::reply);
        for(int i=0;i<kMaxClusterFriendly;++i) {
            if(reply[i]!=(i<dropped?0x8000:key[i]))throw std::logic_error("mismatched prefix");
        }
        std::clog<<case52<<'\t'<<mode52<<'\t'<<country<<'\t'<<seed<<'\t'<<stage<<'\t'<<dropped<<'\t'
                 <<g.signature<<'\t'<<g.ply1_score<<'\t'<<g.ply2_delta<<'\t'<<g.ply3_gain<<'\t'
                 <<g.total_score<<'\t'<<g.rank_key<<'\t'<<g.potential_delta<<'\t';
        for(auto k:key){if(!k)break;std::clog<<k<<',';}
        std::clog<<'\n';
    };
    char stage53='g';
''')
before('        if (scores) scores->remember(evaluation_key(ctx, pop[0], reply_identity), pop[0]);',"        record53(pop[0],stage53);stage53='m';")
before('        if (scores) scores->remember(evaluation_key(ctx, g, identity), g);','        record53(g,stage53);')
before('        const int k_el =',"        for(int i=0;i<pop_size;++i) record53(pop[i],'p');\n        stage53='f';")
before('            deepen(fg);',"            record53(fg,'a');")
before('            shared_blocked_reply = true;',"            record53(g,'b');")
before('            scores->fold_blocked_replies',"            stage53='r';")
before('            const int limit = std::min',"            stage53='d';")
before('    const auto& surge = ctx.surge;', "    record53(best,'w');++calls52;")
with dst.open('x',encoding='utf8',newline='\n')as f:f.write(s)
