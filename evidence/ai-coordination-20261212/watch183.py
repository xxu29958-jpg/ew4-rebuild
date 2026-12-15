"""Observe existing simulated results in temporary source copies. No simulation calls added."""
from pathlib import Path
import sys
repo, here, out = map(Path, sys.argv[1:])
sys.path.insert(0, str(here))
from make145 import edit

prefix = r'''
#include <iostream>
namespace {
template<class... T> void event183(const char* tag, const T&... fields) {
    std::cerr << tag;
    ((std::cerr << '\t' << fields), ...);
    std::cerr << '\n';
}
}
'''
def put(file, code):
    with (out/file).open('x',encoding='utf8',newline='\n') as f:
        f.write(prefix+code)

s=(repo/'src/rules/ai_oep_tactics.cpp').read_text(encoding='utf8')
def at(match, change):
    global s
    s=edit(s,match,change+'\n'+match)

at('    SplitMix64 rng{seed};', r'''    const auto& start183 = ctx.initial_state;
    const auto world183 = [&](int i){return i < 0 ? -1 : start183.tiles[i].world_tile;};
    const auto& field183 = ctx.root_potential;
    event183("K",lead_request.source,country,battle.round,ctx.directive_target,int(ctx.directive_mission),
             ctx.mission_weight,world183(ctx.objective_idx),n_units,start183.enemy_count,start183.tile_count,
             ctx.w_off,ctx.w_def,field183.weight_sum,field183.lambda,seed);
    for(int u=0;u<n_units;++u){
        const auto& unit=start183.friendlies[u];
        const int start=world183(unit.tile_idx);
        event183("U",u,start,position.tiles.at(start).unit->identity,unit.strength,unit.movement,int(unit.max_range),
                 int(unit.category),ctx.order_distance[unit.tile_idx],ctx.action_counts[u],int(field183.weights[u]));
        for(int w:ctx.legal_vacant_world_landings[u])event183("L",u,w,int(ctx.tile_map.find(w)));
        for(int i=0;i<ctx.action_counts[u];++i){
            const auto& act=ctx.actions[u][i];
            int loc=act.landing_idx<0 ? int(unit.tile_idx) : int(act.landing_idx);
            const auto& t=start183.tiles[loc];
            event183("A",u,i,int(act.kind),world183(loc),world183(act.target_idx),act.prior_score,
                     act.is_objective_capture,act.requires_vacant_landing,act.is_retreat,act.is_filler,
                     int(t.owner_side),int(t.city_value),int(t.supply_value),int(t.choke_val),
                     ctx.order_distance[loc],field183.potential[loc],int(t.occupant_side));
        }
    }
    const auto see183 = [&](const char* phase,const OepGenome& g){
        event183(phase,g.signature,g.ply1_score,g.has_ply2,g.ply2_delta,g.has_ply3,g.ply3_gain,
                 g.total_score,g.potential_delta,g.rank_key);
        for(int i=0;i<n_units;++i){
            int u=g.order[i];
            event183("O",i,u,int(g.action_idx[u]),int(g.blitz_idx[u]));
        }
    };''')
at('        if (slot) *slot = {key, g};','        see183("S",g);')
at('    const int baseline_total_score = pop[0].total_score;','    see183("G",pop[0]);')
at('        if (scores) scores->remember(evaluation_key(ctx, g, identity), g);','        see183("D",g);')
at('        // Only the winner is consumed. Avoid sorting the rest of the fixed buffer.',
   '        for(int i=0;i<fin_count;++i)see183("F",finalists[i]);\n        see183("E",earlier);')
at('    const auto& surge = ctx.surge;','    see183("B",best);')
put('tactic183.cpp',s)

s=(repo/'src/rules/ai_oep_rollout.cpp').read_text(encoding='utf8')
at('    // 1. Material & casualties.', '    const double obj183=score;')
at('    // 2. City / port / objective control & durability breaches.', '    const double material183=score;')
at('    score += static_cast<double>(m.durability_tiers_breached * 24) * ctx.w_siege;',
   '    const double city183=score;\n    int march183=0;')
at('            score += mission_progress(ctx, f0, f0.start_tile_idx, f1.tile_idx);',
   '            march183 += mission_progress(ctx, f0, f0.start_tile_idx, f1.tile_idx);')
at('    m.score = static_cast<int>(std::lround(score));',
   r'''    event183("R",g.signature,obj183,material183-obj183,city183-material183,march183,
             score-city183-march183,score,m.illegal_wait_degrades);
    for(int u=0;u<n;++u){
        const auto& unit=s1.friendlies[u];
        event183("Y",u,unit.tile_idx<0?-1:s1.tiles[unit.tile_idx].world_tile,unit.strength,unit.alive);
    }''')
put('roll183.cpp',s)
