"""Isolated observer, records only the real decision. No speculative extra samples."""
from pathlib import Path
import sys

d=Path(__file__).resolve().parent
sys.path.insert(0,str(d))
from make145 import edit
root,target=map(Path,sys.argv[1:])
target.mkdir()


def emit(name,source):
    with (target/name).open("x",encoding="utf8",newline="\n") as f:
        f.write(source)


code=(d/"transfer75.cpp").read_text("utf8")
begin=code.index("        Record prior,worlds,plans;")
end=code.index("        JointDecisionTrace t;",begin)
code=code[:begin]+"        Record plans;\n"+code[end:]
code=edit(code,r"\tcontacts\tsupport\thypotheses\tvirtual\tbelief\tworlds",r"\tvisits\tproof")
code=edit(code,r"contacts<<'\t'<<support<<'\t'<<hypotheses<<'\t'<<ghosts<<'\t'<<prior.hash()<<'\t'<<worlds.hash()",
          r"t.determinizations_used<<'\t'<<proof")
code=edit(code,"t.adjudication_mode,t.determinizations_used,t.adjudication_finalists,",
          "t.adjudication_mode,t.adjudication_finalists,t.expanded_nodes,t.max_search_depth,")
code=edit(code,"c.infeasibility_reason,c.nodes_evaluated,c.root_visits,c.belief_draws,","c.infeasibility_reason,")
code=edit(code,"c.effective_visits,c.search_horizon,c.risk_support,","c.search_horizon,")
code=edit(code,"        int spent=0;", """        plans.part(int(t.adjudicated.basis),t.ordinary_shortlist_count,t.surge_considered,t.surge_admitted,
                   t.fell_back_to_local,t.fallback_reason);
        for (int slot:t.adjudicated.slots) plans.part(slot);
        int spent=0;""")
code=edit(code,"            for(const auto& a:c.directives){","""            const auto& p=c.anticipated_counter;
            plans.part(p.kind,p.target_sector,p.estimated_pressure,p.threatened_link,p.actor_unit_id,
                       p.from_tile,p.to_tile,p.eta_rounds);
            for(int tile:p.path) plans.part(tile);
            for(int sector:c.counter_mitigation_sectors) plans.part(sector);
            for(const auto& a:c.directives){""")
emit("native.cpp",edit(code,"        JointDecisionTrace t;","        JointDecisionTrace t;\n        const int proof=-1;"))

code=edit(code,"int main(int argc,char**argv) try {",'''#include "dump145.hpp"
int main(int argc,char**argv) try {''')
code=edit(code,"if(argc!=2","if(argc!=4")
code=edit(code,"    const fs::path assets=argv[1];","""    const fs::path assets=argv[1];
    std::ofstream detail(argv[2]);
    const int mode=std::stoi(argv[3]);
    if (!detail || (mode!=0 && mode!=1)) return 3;""")
code=edit(code,"        JointDecisionTrace t;","""        JointDecisionTrace t;
        audit145::sink.start(96,mode);""")
code=edit(code,"        const auto stop=Clock::now();","""        const auto stop=Clock::now();
        audit145::sink.armed=false;
        const int proof=audit145::sink.gates[0];
        audit145::dump(detail,key,t,g.position,seat);""")
emit("observed.cpp",code)
body=(root/"src/rules/theater_ismcts.cpp").read_text("utf8")
body=edit(body,"    bool fixed_terminal_tree() const { return constant_panel(); }",
     "    bool fixed_terminal_tree() const { return audit145::sink.variant && constant_panel(); }")
key="    ew4::search::run(model, limits, canonical_count, trace);"
body=edit(body,key,"""    auto& s=audit145::sink;
    if (s.armed) {
        if (++s.runs!=1 || !CandidateDecision::active(country) || limits.max_node_budget!=96)
            throw std::logic_error("invalid decision");
        s.prefix=static_cast<int>(canonical_count);
        s.stage=limits.staged;
        s.probe=limits.probe_index;
        s.screen=limits.screen_mode;
        audit145::Observed observed;
        static_cast<JointDecisionTrace&>(observed)=std::move(trace);
        ew4::search::run(model,limits,canonical_count,observed);
        s.gates[0]=model.constant_panel();
        trace=std::move(static_cast<JointDecisionTrace&>(observed));
        return;
    }
"""+key)
emit("probe.cpp",'#include "hook145.hpp"\n'+body)
dump=(d/"dump145.hpp").read_text("utf8")
dump=edit(dump,r"    if (t.shared_from >= 0) os << '\t' << t.shared_from;",
          r"    os << '\t' << t.shared_from << '\t' << t.composed_leaves << '\t' << t.reused_steps;")
dump=edit(dump,r"    for (int i : v.keys) os << '\t' << i;",
          r"""    for (int i : v.keys) os << '\t' << i;
    os << '\t' << v.extension << '\t' << v.pending_layer;""")
emit("dump145.hpp",dump)
