"""Explain the continuation terms on the same local decision without replaying evolution."""
from pathlib import Path
import sys
repo,here,out=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit

def put(file,code):
    with (out/file).open("x",encoding="utf8",newline="\n")as f:f.write(code)

s=(repo/"src/rules/ai_oep_tactics.cpp").read_text(encoding="utf8")
pivot='    const std::uint64_t seed = compute_oep_seed(ctx, battle.round);'
s=edit(s,pivot,r'''    if(country!=23 || battle.round!=1 || lead_request.source!=5075 || ctx.directive_target!=5509)
        throw std::logic_error("unexpected root");
    const auto prototype=make_baseline_greedy_genome(ctx);
    auto picked=prototype;
    picked.blitz_idx[0]=1;
    picked.signature=compute_genome_signature(picked,n_units);
    if(prototype.signature!=8505272409088809719ULL || picked.signature!=375060906650843852ULL ||
       evaluation_key(ctx,picked,OepIdentity::simulation)!=evaluation_key(ctx,prototype,OepIdentity::simulation))
        throw std::logic_error("not the same three moves");
    for(int j=0;j<ctx.initial_state.enemy_count;++j){
        const auto& f=ctx.initial_state.enemies[j];
        int w=ctx.initial_state.tiles[f.tile_idx].world_tile;
        const auto& cell=position.tiles.at(w);
        int n=*cell.force_country();
        std::cerr<<"V\t"<<j<<'\t'<<n<<'\t'<<position.countries.at(n).name<<'\t'<<w<<'\t'<<int(f.behavior)
                 <<'\t'<<f.strength<<'\t'<<f.max_movement<<'\n';
    }
    for(int i:{4,6,10,0}){
        auto g=prototype;
        g.action_idx[0]=static_cast<std::int8_t>(i);
        g.blitz_idx[0]=0;
        g.signature=compute_genome_signature(g,n_units);
        LocalClusterState after{};
        g.ply1_score=simulate_ply1_genome(ctx,g,after).score;
        const int goal=after.tiles[after.friendlies[0].tile_idx].world_tile;
        std::cerr<<"C\t"<<goal<<'\n';
        evaluate_flexible_horizon(ctx,g,after,true,nullptr);
        std::cerr<<"Q\t"<<goal<<'\t'<<g.ply1_score<<'\t'<<g.ply2_delta<<'\t'<<g.ply3_gain<<'\t'<<g.total_score<<'\n';
    }
    throw EndLocal183{};
''' + pivot)
put('front183.cpp', '#include <iostream>\nstruct EndLocal183 {};\n'+s)
s=(repo/"src/rules/ai_oep_rollout.cpp").read_text(encoding="utf8")
def at(needle, added):
    global s
    s=edit(s,needle,added+'\n'+needle)
for state,slot in [('s2','eslot'),('s3','fslot')]:
    marker= '        if (best_kind == OepActionKind::move_only) {\n            (void)sim_execute_move(ctx, '+state+','
    at(marker,'''        const auto world183=[&](int x){return x<0 ? -1 : '''+state+'''.tiles[x].world_tile;};\n'''
        +r'''        std::cerr<<"'''+state+r'''\t"<<int('''+slot+r''')<<'\t'<<world183(orig_idx)<<'\t'<<int(best_kind)
                 <<'\t'<<world183(best_land)<<'\t'<<world183(best_tgt)<<'\t'<<'''+('best_score' if state=='s2' else 'best_sc')+r'''<<'\n';''')
at('    for (int e = 0; e < s3.enemy_count; ++e) {\n        const auto& e2',
   r'''    const double objective183=gain;''')
at('    for (int f = 0; f < s3.friendly_count; ++f) {\n        if (!pre_turn2_alive',
   r'''    const double other183=gain;''')
at('    for (int i = 0; i < s3.tile_count; ++i) {\n        const auto& t2',
   r'''    const double ours183=gain;''')
at('                gain += static_cast<double>(t2.city_value) * ctx.w_off;',
   r'''                std::cerr<<"J\t"<<t2.world_tile<<'\t'<<int(t2.city_value)<<'\t'<<int(t2.construction_type)<<'\n';''')
at('    return std::max(0, static_cast<int>(std::lround(gain)));',
   r'''    std::cerr<<"T\t"<<objective183<<'\t'<<other183-objective183<<'\t'<<ours183-other183<<'\t'<<gain-ours183<<'\t'<<ply3_breaches<<'\n';''')
put('detail183.cpp','#include <iostream>\n'+s)
s=(here/'country147.cpp').read_text(encoding='utf8')
s=edit(s,'            decision_observer=&w;',r'''            if(tick==3){
                const auto snapshot183=encoded();
                ensure(sha(snapshot183)==settled,"input for tactic");
                std::ofstream out(saves/"tick3.ew4save",std::ios::binary);
                out.write(reinterpret_cast<const char*>(snapshot183.data()),std::streamsize(snapshot183.size()));
                out.close();ensure(bool(out),"write");
            }
            decision_observer=&w;''')
s=edit(s,'}catch(const std::exception& e)', '}catch(const EndLocal183&){return 0;}catch(const std::exception& e)')
put('local183.cpp','struct EndLocal183 {};\n'+s)
