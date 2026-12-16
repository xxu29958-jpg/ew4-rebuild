"""One real decision, then identical controllers. Enable mode 2 only for sustained deployment tests."""
from pathlib import Path
import sys
base=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(base))
from make145 import edit
root,d=map(Path,sys.argv[1:3])
d.mkdir()
def output(f,text):
    with (d/f).open("x",encoding="utf8",newline="\n")as out:out.write(text)

section=(root/"src/rules/theater_joint_candidates.cpp").read_text("utf8")
section=edit(section,"if (CandidateDecision::active(country) && !sec.summary.player_owned)",
                    "if (observationMask259 && CandidateDecision::active(country) && !sec.summary.player_owned)")
output("step.cpp","extern bool observationMask259;\n"+section)
world=(root/"tools/playthrough.cpp").read_text("utf8")
world=edit(world,'        if (mode == "resume-world") {',r'''        if (mode == "resume-world") {
            require(argc==10,"Need a mode");
            variant259=read_decimal<int>(argv[9],"mask");
            require(variant259>=0 && variant259<=2,"bad mask");
            argc=9;''')
world=edit(world,"        ++steps;\n        if (trace) trace->step",r'''        ++steps;
        observationMask259=variant259==2 || (variant259==1 && steps==1);
        if (trace) trace->step''')
world=edit(world,"            const auto tick = runtime::advance_computer_play(game, catalog.definitions,\n                current.relationship_group == friendly_group ? human_policy : opposition);",r'''            JointDecisionTrace review;
            const auto tick = runtime::advance_computer_play(game, catalog.definitions,
                current.relationship_group == friendly_group ? human_policy : opposition, &review);
            if(steps==1)require(planning && !review.candidates.empty(),"invalid initial cut");
            if(!review.candidates.empty()) {
                require(review.nodes_evaluated<=96, "overspend");
                std::cout<<"R "<<steps<<' '<<actor_round<<' '<<acting_country<<' '<<review.chosen_candidate_id
                         <<' '<<review.nodes_evaluated<<' '<<review.info_set_hash<<' '<<observationMask259<<'\n';
                for(const auto& c:review.candidates) {
                    if(c.id!=review.chosen_candidate_id)continue;
                    for(const auto& u:c.directives) {
                        std::cout<<"D "<<steps<<' '<<u.sector<<' '<<int(u.mission)<<' '<<u.target
                           <<' '<<u.budget_floor.money<<' '<<u.budget_floor.industry<<' '<<u.budget_floor.food;
                        for(auto id:u.assigned_reserves)std::cout<<' '<<id;
                        std::cout<<'\n';
                    }
                }
            }''')
world=edit(world,"            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,advisor_seed,",
    "            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,campaign_seed.value_or(advisor_seed),")
output("duel.cpp",'#include "rules/theater_joint_tree.hpp"\nbool observationMask259=false;\nstatic int variant259=0;\n'+world)
