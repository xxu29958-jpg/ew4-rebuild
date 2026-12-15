"""Augment the 145 observer with a projection-only trace, outside the game."""
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[4] if len(sys.argv)>4 else str(Path(__file__).resolve().parent))
from make145 import edit
repo,old,out=map(Path,sys.argv[1:4])
out.mkdir(exist_ok=True)
def write(name,x):
    with (out/name).open("x",encoding="utf-8",newline="\n")as f:
        f.write(x)
header=r"""#pragma once
#include <fstream>
#include <string>
#include <iomanip>
#include "hook145.hpp"
namespace sample192 {
inline std::ofstream out;
inline std::string which;
inline const std::vector<ew4::rules::JointCandidate>* pool=nullptr;
inline int slot=-1;
inline int tick=0;
inline bool evaluating=false;
template<class... T> void send(char tag,const T &...args){
    if(!pool)return;
    out<<which<<'\t'<<slot<<'\t'<<tick<<'\t'<<tag;
    ((out << '\t' << args), ...);
    out<<'\n';
}
}
"""
write("parts192.hpp",header)
h='#include "parts192.hpp"\n'
p=(old/"probe145.cpp").read_text(encoding="utf-8")
p=edit(p,"    if(!detail)return 3;",r"""    sample192::out.open(std::string(argv[4])+".parts");
    sample192::out<<std::setprecision(17);
    if(!detail||!sample192::out)return 3;""")
p=edit(p,"        audit145::sink.start",'''        sample192::which=key;
        sample192::tick=0;
        audit145::sink.start''')
write("probe192.cpp",h+p)
s=(old/"search145.cpp").read_text(encoding="utf-8")
call="        ew4::search::run(model, limits, canonical_count, observed);"
s=edit(s,call,"        sample192::pool=&observed.candidates;\n"+call+"\n        sample192::pool=nullptr;")
write("search192.cpp",h+s)
v=(repo/"src/rules/theater_forward_state.cpp").read_text(encoding="utf-8")
v=edit(v,"    AbstractTheaterWorld world = base_world;",'''    AbstractTheaterWorld world = base_world;
    if(sample192::pool){
        int i=0;
        sample192::slot=-1;
        for(const auto& c:*sample192::pool){
            if(&c.directives==&directives)sample192::slot=i;
            ++i;
        }
        ++sample192::tick;
        sample192::send('W',directives.size(),world.use_bayesian_eval,world.legacy_eval,world.player_advance_pressure);
    }''')
v=edit(v,"            if (track_source && source_front < 0) continue;",'''            if (track_source && source_front < 0) {
                sample192::send('U',dir.sector,rid,res.home_sector,source_front,res.strength,-1,0,pri_idx);
                continue;
            }''')
v=edit(v,"            const int effective_add = arrival(res.strength, eta);",'''            const int effective_add = arrival(res.strength, eta);
            sample192::send('U',dir.sector,rid,res.home_sector,source_front,res.strength,eta,effective_add,pri_idx);''')
v=edit(v,"            apply_support(*dst, line, support[0], support[1]);",'''            sample192::send('P',dir.sector,dst->local_funds[0],dst->local_funds[1],
                            dir.budget_floor.money,dir.budget_floor.industry,support[0],support[1],line.own_strength);
            apply_support(*dst, line, support[0], support[1]);''')
v=edit(v,"        const int hex_speed = std::max(2, st->lead_own_movement / 2);",'''        const int hex_speed = std::max(2, st->lead_own_movement / 2);
        sample192::send('M',st->sector,int(dir.mission),dir.target,st->lead_own_unit_id,st->lead_own_tile,
                        st->best_attack_target,target_dist,hex_speed,pure_naval_vs_land,st->land_own_strength,
                        st->own_strength,st->committed_in_strength,st->uncommitted_reserve_strength,st->home_thinned_amount);''')
v=edit(v,"    const int base_world_score = evaluate_abstract_world(world, defs, country, nation);",'''    sample192::evaluating=true;
    const int base_world_score = evaluate_abstract_world(world, defs, country, nation);
    sample192::evaluating=false;
    sample192::send('T',world.command_coordination,switch_penalty,base_world_score);''')
v=edit(v,"            const double lambda_risk_local =",'''            const double old192=score_d;
            const double lambda_risk_local =''')
v=edit(v,"                // 1. V_hold:",'''                const double sub192=score_d;
                // 1. V_hold:''')
v=edit(v,"                score_d -= lambda_risk_local * stakes * static_cast<double>(ssf.predictive_sigma);",
       '''                score_d -= lambda_risk_local * stakes * static_cast<double>(ssf.predictive_sigma);
                if(sample192::evaluating)sample192::send('L',s.sector,k,ssf.initial_own_strength,
                   sf.own_strength,sf.enemy_strength,sf.allied_strength,sf.supply_health,
                   sf.target_tile,ssf.p_front_hold,ssf.p_siege_capture,ssf.advance_momentum_f,ssf.predictive_sigma,
                   score_d-sub192);''')
v=edit(v,"        }\n        return static_cast<int>(std::lround(score_d));",'''            if(sample192::evaluating)sample192::send('S',s.sector,s.own_strength,s.enemy_strength,s.lead_own_unit_id,
                s.lead_own_tile,s.land_lead_unit_id,s.primary_subfront,score_d-old192,score_d);
        }
        return static_cast<int>(std::lround(score_d));''')
write("state192.cpp",h+v)
