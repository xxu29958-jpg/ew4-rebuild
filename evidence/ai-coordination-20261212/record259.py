"""Build observation units from the selected snapshot without changing the library."""
from pathlib import Path
import sys
here=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit

root,d=map(Path,sys.argv[1:3])
d.mkdir()
def emit(name,body):
    with (d/name).open("x",encoding="utf8",newline="\n") as f:f.write(body)

emit("seen259.hpp",r'''#pragma once
#include <fstream>
#include <string>
#include <stdexcept>
#include "rules/ai_candidate.hpp"

namespace observation259 {
inline std::ofstream rows;
inline std::string key;
inline bool open=false;
template<class ...T> void note(const char* name,const T&... xs) {
    if(!open) return;
    rows<<key<<'\t'<<name;
    ((rows<<'\t'<<xs),...);
    rows<<'\n';
}
}
''')
import subprocess
subprocess.run([sys.executable,"-B","-I","-S","-X","utf8",here/"collect258.py",root,d/"base"],check=True)
native=(d/"base"/"native.cpp").read_text("utf8")
native=edit(native,"if(argc!=2","if(argc!=3")
native=edit(native,"    const fs::path assets=argv[1];",'''    const fs::path assets=argv[1];
    observation259::rows.open(argv[2]);
    if(!observation259::rows)throw std::logic_error("cannot open detail");''')
native=edit(native,"        const auto start=Clock::now();",'''        observation259::key=key;
        observation259::open=true;
        const auto start=Clock::now();''')
native=edit(native,"        const auto save=[&]()",'''        for(const auto& c:t.candidates) {
            observation259::note("C",c.id,c.feasible,c.nodes_evaluated,c.allocator_stage_reached,
                      c.base_score,c.switch_penalty,c.total_score,c.expected_belief_score,c.worst_belief_score,
                      c.binding_determinization,c.anticipated_counter.kind,c.anticipated_counter.to_tile,
                      c.counteraction_kind,c.counter_to_tile);
            for(const auto& u:c.directives){
                observation259::note("D",c.id,u.sector,int(u.mission),u.target,u.priority,
                    u.budget_floor.money,u.budget_floor.industry,u.budget_floor.food,
                    u.committed_round,u.reviewed_round,u.lead_commander_id);
                for(auto id:u.assigned_reserves)
                    observation259::note("U",c.id,u.sector,id);
            }
        }
        observation259::open=false;
        const auto save=[&]()''')
native=edit(native,"        if(spent!=t.nodes_evaluated)",'''        if(!observation259::rows) throw std::logic_error("write failed");
        if(spent!=t.nodes_evaluated)''')
emit("run.cpp",native.replace('#include <bit>','#include <bit>\n#include "seen259.hpp"'))
header='#include "seen259.hpp"\n'
src=root/"src/rules"
q=(src/"theater_joint_candidates.cpp").read_text("utf8")
q=edit(q,"    auto res = partition_sector_scsa_subfronts",'''    const int original=sec.best_attack_target, focus=sec.summary.key_city;
    const int distance=sec.best_target_distance, amount=sec.attack_value, prior=sec.target_unobserved_prior;
    auto res = partition_sector_scsa_subfronts''')
q=edit(q,"    return res.filtered_disconnected_enemy;",'''    if(observation259::open && CandidateDecision::active(country)){
        const auto it=std::find_if(sec_targets.begin(),sec_targets.end(),[&](const auto& t) {
            return t.tile==sec.best_attack_target;
        });
        if(it==sec_targets.end() && sec.best_attack_target>=0)throw std::logic_error("no row");
        if(!sec.summary.player_owned && !split_player_sector) {
            observation259::note("S",sec.summary.sector,sec.summary.subfront_count,sec.summary.primary_subfront,
                 int(sec.summary.suggested_mission),sec.summary.target_tile,original,distance,amount,prior,
                 sec.best_attack_target,sec.best_target_distance,sec.attack_value,sec.target_unobserved_prior,
                 it!=sec_targets.end()?it->min_d:4,it!=sec_targets.end()?it->value:0,
                 it!=sec_targets.end()?it->unobserved_prior:0,focus,sec.summary.key_city,sec.approaching_strength,
                 pri.key_city_tile,pri.target_tile,sec.summary.subfronts[1-sec.summary.primary_subfront].target_tile,
                 sec.summary.subfronts[1-sec.summary.primary_subfront].key_city_tile);
        }
    }
    return res.filtered_disconnected_enemy;''')
emit("sector.cpp",header+q)
q=(src/"theater_forward_state.cpp").read_text("utf8")
q=edit(q,"                st->order_march_turns = march_turns;",'''                if(st->subfront_count==2) {
                    const auto& base=*base_world.find(st->sector);
                    const auto& primary=base.sim_subfronts[pri_idx].state;
                    const auto& secondary=base.sim_subfronts[1-pri_idx].state;
                    observation259::note("M",st->sector,int(dir.mission),dir.target,dir.assigned_reserves.size(),
                        st->best_attack_target,st->best_target_distance,target_dist,hex_speed,march_turns,
                        primary.target_tile,primary.best_target_distance,secondary.target_tile,
                        secondary.best_target_distance,primary.key_city_tile,secondary.key_city_tile,
                        st->own_strength,st->land_own_strength,st->approaching_strength);
                }
                st->order_march_turns = march_turns;''')
q=edit(q,"            const int effective_add = arrival(res.strength, eta);",'''            const int effective_add = arrival(res.strength, eta);
            if(active && (dst->subfront_count==2 || (home && home->subfront_count==2)))
                observation259::note("V",dst->sector,int(dir.mission),dir.target,pri_idx,rid,
                    res.home_sector,source_front,res.strength,eta,effective_add,int(res_can_land),
                    dst->own_strength,dst->land_own_strength);''')
emit("forward.cpp",header+q)
