"""Generate the counterfactual from the instrumented copy, not the live tree.
Usage: python innsbruck51-bridge.py trace.cpp directive44-choice.cpp <output-dir>
Use on the two pre-100 checkpoints and the old pre-101 checkpoint only.
"""
from pathlib import Path
import sys
src,driver,out=map(Path,sys.argv[1:])
s=src.read_text(encoding='utf8')
c=driver.read_text(encoding='utf8')
def fragment(a,b):
    return s[s.index(a):s.index(b,s.index(a))]
diag=fragment('    int sample_pass = 0;','    log51(pop[0],"greedy",0);')
diag+=fragment('    const auto study51 =','    study51(best,"reprice",0);')
diag=diag.replace('piece51(ctx.initial_state.friendlies[k],a51->friendlies[k],b51->friendlies[k]);',r'''const auto* orig51=&ctx.initial_state.friendlies[k];
                if (k>=n_units) {
                    orig51=nullptr;
                    for (int h51=0;h51<ctx.initial_state.spent_friendly_count;++h51) {
                        const auto& prior51=ctx.initial_state.spent_friendlies[h51];
                        if (prior51.tile_idx==a51->friendlies[k].tile_idx) orig51=&prior51;
                    }
                    if(!orig51)std::abort();
                }
                piece51(*orig51,a51->friendlies[k],b51->friendlies[k]);''')
diag=diag.replace('test51.ply1_score=simulate_ply1_genome(ctx,test51,first_s51).score;',r'''const auto details51=simulate_ply1_genome(ctx,test51,first_s51);
        test51.ply1_score=details51.score;
        if(details51.illegal_wait_degrades)std::abort();''')
diag+=r'''
    for(int k=0;k<ctx.initial_state.tile_count;++k) {
        const auto& t51=ctx.initial_state.tiles[k];
        if(t51.world_tile==7017 || t51.world_tile==7448 || t51.world_tile==6797) {
            std::cout << "site\t" << t51.world_tile << '\t' << int(t51.owner_side) << '\t'
                      << t51.city_value << '\t' << t51.initially_threatened_own_site << '\t' << int(t51.fire) << '\n';
        }
    }
    for(int combo51=0;combo51<2;++combo51) {
        OepGenome test51{};
        int found51=0;
        for(int k=0;k<n_units;++k) {
            test51.order[k]=static_cast<std::int8_t>(k);
            const int at51=tile51(ctx.initial_state.friendlies[k].tile_idx);
            const int desired51=(at51==7017?7448:at51==7018?7017:(at51==8095 && combo51)?8526:-1);
            if(desired51<0)continue;
            for(int h51=1;h51<ctx.action_counts[k];++h51) {
                const auto& act51=ctx.actions[k][h51];
                if(act51.kind==OepActionKind::move_only && tile51(act51.landing_idx)==desired51) {
                    found51|=(at51==7017?1:at51==7018?2:4);
                    test51.action_idx[k]=static_cast<std::int8_t>(h51);
                    break;
                }
            }
        }
        if(found51!=((lead_request.source==7017?3:2)|(combo51?4:0))) std::abort();
        study51(test51,"cover",combo51);
    }
    std::cout.flush();
    std::clog.flush();
    std::exit(std::cout && std::clog ? 0:2);
'''
m='    SplitMix64 rng{seed};'
assert s.count(m)==1
s='#include <cstdlib>\n'+s.replace(m,'    if(country==14) {\n'+diag+'    }\n'+m)
# First verify the chain in one separate copy with the original movement rules.
c=c.replace('Watch w;',r'''require(seat==14 && (source==7017 || source==7018),"cut");
    {
        auto chain=original.state;
        auto& map51=chain.position;
        const auto step51=[&](int from,int to,std::uint64_t identity) {
            const auto sight51=compute_theater_visibility(map51,defs,seat);
            const auto legal51=query_movement(map51,defs,from,{seat,true,-1,sight51,MovementVisibilityMode::restrict_to_visible});
            require(std::ranges::find(legal51.destinations,to)!=legal51.destinations.end(),"destination");
            const int who51=map51.tiles.at(to).country.value_or(-1);
            const auto applied51=execute_movement(map51,defs,seat,from,to,chain.battle,
                        chain.battle_random,chain.platform_random,false,&chain.headquarters,sight51);
            require(applied51.status==MovementStatus::applied && map51.tiles.at(to).unit &&
                    map51.tiles.at(to).unit->identity==identity && map51.tiles.at(to).force_country()==seat,"apply");
            std::cout << "applied\t" << identity << '\t' << from << '\t' << to << '\t'
                      << who51 << '\t' << map51.tiles.at(to).country.value_or(-1) << '\n';
        };
        if(source==7017)step51(7017,7448,100);
        step51(7018,7017,101);
        step51(8095,8526,182);
        require(persistence::encode_game_save(original.state,original.generation,defs,original.viewport)==bytes,
                "changed source");
    }
    Watch w;''')
c=c.replace('OepDecisionTelemetry t;', 'OepDecisionTelemetry telemetry;').replace('{ t=d;', '{ telemetry=d;').replace('const auto& t=w.t;', 'const auto& t=w.telemetry;')
for path,body in [('bridge.cpp',s),('chain.cpp',c)]:
    with (out/path).open('x',encoding='utf8',newline='\n')as f:f.write(body)
