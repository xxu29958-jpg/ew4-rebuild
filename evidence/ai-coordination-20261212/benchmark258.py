"""Separate paired solver clocks, with graph counters in a separate build."""
from pathlib import Path
import sys

d=Path(__file__).resolve().parent
sys.path.insert(0,str(d))
from make145 import edit
source,out=map(Path,sys.argv[1:])
out.mkdir()
code=(source/"src/rules/theater_ismcts.cpp").read_text("utf8")
code=edit(code,"    bool fixed_terminal_tree() const { return constant_panel(); }",
          "    bool fixed_terminal_tree() const { return allow258 && constant_panel(); }")
at="    ew4::search::run(model, limits, canonical_count, trace);"
code=edit(code,at,"""    const auto start258=std::chrono::steady_clock::now();
"""+at+"""
    elapsed258=std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now()-start258).count();""")
(out/"solver.cpp").write_text("""#include <chrono>
extern bool allow258;
extern long long elapsed258;
"""+code,"utf8",newline="\n")

probe=(d/"transfer75.cpp").read_text("utf8")
begin=probe.index('    std::cout<<"key')
end=probe.index("    std::string key,hash,path;",begin)
probe=probe[:begin]+probe[end:]
probe=edit(probe,"int main(int argc,char**argv) try {",r"""
#ifdef GRAPH258
#include "meters241.hpp"
#endif
bool allow258=false;
long long elapsed258=0;

static void strip_counts(JointDecisionTrace& t) {
    t.nodes_evaluated=0;
    t.final_nodes_spent=0;
    t.determinizations_used=0;
    for(auto& k:t.candidates) {
        k.nodes_evaluated=k.root_visits=k.belief_draws=k.effective_visits=k.risk_support=0;
    }
}
int main(int argc,char**argv) try {""")
a=probe.index("        Record prior,worlds,plans;")
b=probe.index("    PROCESS_MEMORY_COUNTERS m{};",a)
probe=probe[:a]+r"""
        CandidateDecision scope(seat,true);
#ifdef GRAPH258
        constexpr int pairs=1;
#else
        constexpr int pairs=10;
#endif
        JointDecisionTrace first;
        for(int rep=0;rep<pairs;++rep) for(int j=0;j<2;++j) {
            allow258=(j+rep)%2!=0;
            elapsed258=0;
#ifdef GRAPH258
            meters241::graph={};
#endif
            const auto started=Clock::now();
            auto sample=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            const auto dt=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-started).count();
            if (sample.nodes_evaluated>96 || sample.adjudication_mode!="ismcts_ucb")
                throw std::logic_error("scope "+key);
            std::cout<<key<<' '<<rep<<' '<<j<<' '<<allow258<<' '<<sample.nodes_evaluated<<' '
                     <<sample.chosen_candidate_id<<' '<<dt<<' '<<elapsed258;
#ifdef GRAPH258
            for (auto n:meters241::graph) std::cout<<' '<<n;
#endif
            std::cout<<'\n';
            strip_counts(sample);
            if(!rep && !j) first=std::move(sample);
            else if(first!=sample)throw std::logic_error("decision "+key);
        }
        if(g!=ready)throw std::logic_error("mutation "+key);
    }
"""+probe[b:]
(out/"measure.cpp").write_text(probe,"utf8",newline="\n")
