"""One local conditional query, with a separate live intervention on one existing legal endpoint."""
from pathlib import Path
import sys
repo, here, out = map(Path, sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit
def put(file,code):
    with (out/file).open("x",encoding="utf8",newline="\n")as f:f.write(code)
s=(repo/"src/rules/ai_oep_tactics.cpp").read_text(encoding="utf8")
s='#include <iostream>\nextern int scenario183;\nextern bool used183;\n'+s
key='            observe_portfolio(u_slot);'
s=edit(s,key,r'''            if(!used183 && country==23 && battle.round==1 && lead_request.source==5075){
                used183=true;
                if(u_slot || n_units!=3 || plan->intermediate!=5073 || ctx.directive_target!=5509 ||
                   best.signature!=375060906650843852ULL || position.tiles.at(plan->source).unit->identity!=136)
                    throw std::logic_error("unmatched decision");
                const auto& st=ctx.initial_state;
                const auto tile = [&](int i){return i<0 ? -1 : st.tiles[i].world_tile;};
                std::optional<AiPlan> trial183;
                for(int i=0;i<ctx.action_counts[0];++i){
                    const auto& option=ctx.actions[0][i];
                    const bool hold=option.kind==OepActionKind::wait;
                    if(!hold && option.kind!=OepActionKind::move_only)continue;
                    if(hold && !ctx.friendly_can_wait[0])continue;
                    const auto live=action_to_live_plan(ctx,position,definitions,country,vis,0,option);
                    if(!live)continue;
                    const int goal=hold ? live->source : live->intermediate;
                    if(goal==scenario183)trial183=live;
                    if(scenario183!=5073)continue;
                    // Post-selection only, copy the winning sequence, not the world or the AI stream.
                    auto fixed=best;
                    fixed.action_idx[0]=static_cast<std::int8_t>(i);
                    fixed.blitz_idx[0]=0;
                    fixed.signature=compute_genome_signature(fixed,n_units);
                    LocalClusterState after{};
                    const auto first=simulate_ply1_genome(ctx,fixed,after);
                    fixed.ply1_score=first.score;
                    evaluate_flexible_horizon(ctx,fixed,after,true,nullptr);
                    const int start=st.friendlies[0].tile_idx, finish=after.friendlies[0].tile_idx;
                    std::cerr<<"Q\t"<<i<<'\t'<<goal<<'\t'<<ctx.order_distance[finish]<<'\t'
                             <<mission_progress(ctx,st.friendlies[0],start,finish)<<'\t'
                             <<first.illegal_wait_degrades<<'\t'<<fixed.ply1_score<<'\t'<<fixed.has_ply2<<'\t'
                             <<fixed.ply2_delta<<'\t'<<fixed.has_ply3<<'\t'<<fixed.ply3_gain<<'\t'
                             <<fixed.total_score<<'\t'<<fixed.rank_key;
                    for(int j=0;j<n_units;++j)std::cerr<<'\t'<<tile(after.friendlies[j].tile_idx);
                    std::cerr<<'\n';
                    if(goal==5073 && (fixed.total_score!=best.total_score || fixed.rank_key!=best.rank_key))
                        throw std::logic_error("incumbent not reproduced");
                }
                if(!trial183)throw std::logic_error("not an available action");
                plan=trial183;
            }
'''+key)
put('arm183.cpp',s)
s='int scenario183=-1;\nbool used183=false;\n'+(here/'country147.cpp').read_text(encoding='utf8')
s=edit(s,"if(argc!=3 ||","if(argc!=4 ||")
s=edit(s,"    const fs::path assets=", "    scenario183=std::stoi(argv[3]);\n    const fs::path assets=")
s=edit(s,'        snapshot(b,d,seat,false);','        ensure(used183,"missing tactical comparison");\n        snapshot(b,d,seat,false);')
put('home183.cpp',s)
s=(here/'window152.cpp').read_text(encoding='utf8')
s=edit(s,'        final.measure(g, owner, "E");',r'''        for (int goal:{5073,5508,5509,5294,5075}){
            const auto cell=at(b,defs,goal);
            event("Z",goal,cell.host,cell.owner,cell.id,cell.hp);
        }
        final.measure(g, owner, "E");''')
put('window183.cpp',s)
