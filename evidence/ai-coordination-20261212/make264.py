"""Read-only observer in a separate build. Use 3813b0a as base and the station revision as check."""
import sys,subprocess
from pathlib import Path
root,d,prior=map(Path,sys.argv[1:4])
sys.path.insert(0,str(prior))
from pulse254 import change
d.mkdir()
subprocess.run([sys.executable,'-B','-I','-S','-X','utf8',prior/'observe262.py',root,d/'previous',prior],check=True)


def emit(f,t):
    with (d/f).open('x',encoding='utf8',newline='\n')as out:out.write(t)


def old(f):return (d/'previous'/f).read_text('utf8')


def rules(f):return (root/'src/rules'/(f+'.cpp')).read_text('utf8')


head='#include "echo253.hpp"\n'
new='int projected_station_recovery(' in rules('ai_oep_rollout')
t=old('rollout.cpp')
token="            score += static_cast<double>(rec) * 1.4 * ctx.w_def;"
t=change(t,token,r'''            if (ctx.theater_rollout && t1.supply_value>0) {
                const auto &landing=s0.tiles[f1.tile_idx];
                const int source=s0.tiles[f1.start_tile_idx].world_tile;
                const auto &at=ctx.board->tiles.at(source);
                if(!at.unit || at.force_country()!=ctx.country)std::terminate();
                const bool change264=landing.host!=t1.host;
                const bool locked264=f1.fort_cooldown>0||f1.attack_blocked;
                const bool pressure264=f1.morale_pressure!=0;
                const bool request264=at.unit->recovery_requested;
                // This is the source's facility type (public) at the simulated landing.
                const auto& spot=ctx.board->tiles.at(t1.world_tile).construction;
                if(!spot)std::terminate();
                std::cout<<"W "<<audit253::tick<<' '<<observe262::paid.size()<<' '<<f<<' '
                         <<at.unit->identity<<' '<<source<<' '<<t1.world_tile<<' '<<f1.strength<<' '
                         <<f1.max_strength<<' '<<t1.supply_value<<' '<<change264<<' '<<locked264<<' '
                         <<request264<<' '<<pressure264<<' '<<int(f1.fort_cooldown)<<' '<<f1.attack_blocked
                         <<' '<<spot->type<<' '<<int(f1.turns_isolated)<<' '<<rec<<'\n';
            }
'''+token)
emit('rollout.cpp',t)
emit('tactics.cpp',old('tactics.cpp'))
emit('readback254.hpp','#include "receipt262.hpp"\n'+(prior/'readback254.hpp').read_text('utf8'))

t=(prior/'receipt262.hpp').read_text('utf8')
t=change(t,'        witness=&v;',r'''        std::cout<<"Z "<<tick<<' '<<(&v-paid.data())<<' '<<v.score<<'\n';
        witness=&v;''')
emit('receipt262.hpp',t)

t=rules('ai_garrison')
token='        const int value = siege_pressure - pressure + 2 * recovery;'
t=change(t,token,r'''        if (position.city_industry && CandidateDecision::active(country)) {
            const int full=std::min(holder->maximum_strength-holder->strength,station_supply(position,site,definitions));
            if(full>0)std::cout<<"J "<<audit253::tick<<' '<<holder->identity<<' '<<city<<' '<<tile<<' '
                 <<position.countries.at(country).morale_pressure<<' '<<holder->attack_blocked<<' '
                 <<holder->fort_cooldown<<' '<<holder->recovery_requested<<' '<<full<<' '<<recovery<<'\n';
        }
'''+token)
emit('garrison.cpp',head+t)
t=rules('ai_engagement')
token="                    consider(position_gain + 16 * exposure_gain + "+("available"if new else"supply")+" * 2 - 1,"
t=change(t,token,'''                    if (supply>0 && position.city_industry && CandidateDecision::active(country)) {
                        const bool blocked264=tile.construction && tile.construction->type!=255 &&
                            tile.country!=country && can_claim_territory(position,country,tile);
                        std::cout<<"E "<<audit253::tick<<' '<<unit.identity<<' '<<source<<' '<<landing<<' '
                                 <<blocked264<<' '<<supply<<' '<<'''+("available"if new else"supply")+r'''<<'\n';
                    }
'''+token)
if not new:
    t=change(t,'if (supply > origin_supply || exposure_gain > 0)\n','if (supply > origin_supply || exposure_gain > 0) {\n')
    t=change(t,'                             {-1, source, landing, -1, AiPlanKind::move_or_wait});\n            }\n        }\n        if (!can_attack)',
        '                             {-1, source, landing, -1, AiPlanKind::move_or_wait});\n                }\n            }\n        }\n        if (!can_attack)')
emit('engagement.cpp','#include "rules/ai_candidate.hpp"\n'+head+t)

t=rules('unit_turn')
token='        if (country.morale_pressure == 0 && unit.turns_isolated < 2) {'
t=change(t,token,r'''        const int hp264=unit.strength;
        const bool request264=unit.recovery_requested;
        int station264=0;
'''+token)
t=change(t,'                restore_unit_strength(unit,supply);',
           '                restore_unit_strength(unit,supply);\n                station264=unit.strength-hp264;')
token='        finish_unit_fire_and_actions(unit,next_random);'
t=change(t,token,r'''        std::cout<<"Q "<<audit253::tick<<' '<<*next.force_country()<<' '<<unit.identity<<' '<<id<<' '
                 <<hp264<<' '<<unit.maximum_strength<<' '<<supply<<' '<<next.industry_disrupted<<' '
                 <<unit.attack_blocked<<' '<<unit.fort_cooldown<<' '<<request264<<' '<<country.morale_pressure<<' '
                 <<unit.turns_isolated<<' '<<station264<<' '<<unit.strength<<' '<<unit.industrial_replacements<<'\n';
'''+token)
emit('turn.cpp',head+t)
