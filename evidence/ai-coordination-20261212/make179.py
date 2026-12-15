"""Filter only the first country decision. Both rule libraries submit via the normal source."""
from pathlib import Path
import sys
here,repo,out=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit

# Activate one external portfolio before scoring. Keep the original order and all role information.
support="""#include <stdexcept>
namespace handoff179 {
inline unsigned mask = 0;
inline int side = -1;
inline bool ready = false;
}
"""
gate=r'''    if (handoff179::ready) {
        handoff179::ready = false;
        std::vector<JointCandidate> kept;
        std::vector<int> ids;
        std::size_t prefix = 0;
        int external_index = 0;
        for (const auto& c : candidates) {
            if (!c.feasible) continue;
            if (!(c.surge ? handoff179::side == 11 : (handoff179::mask >> external_index++) & 1u)) continue;
            if (!c.from_widening) ++prefix;
            ids.push_back(c.id);
            kept.push_back(c);
        }
        if (!trace.surge_admitted || external_index != 12 || kept.size() != (handoff179::side == 11 ? 8u : 7u))
            throw std::logic_error("unexpected admission");
        auto r = supplied(std::move(kept), prefix);
        if (!r.chosen() || r.candidates.size() != ids.size()) throw std::logic_error("validation");
        for (const auto& c : r.candidates) {
            if (!c.feasible) throw std::logic_error("ineligible");
            std::cerr<<ids.at(c.id)<<' '<<c.nodes_evaluated<<' '<<c.root_visits<<' '<<c.search_horizon
                     <<' '<<c.total_score<<' '<<(&c==r.chosen())<<'\n';
        }
        return r;
    }
'''
joint=(repo/'src/rules/theater_joint_tree.cpp').read_text(encoding="utf-8")
key='    trace.candidates = std::move(candidates);'
assert joint.count(key)==2
joint='#include <iostream>\n'+support+joint.replace(key,gate+key,1)
country=(here/'country147.cpp').read_text(encoding='utf8')
country=edit(country,'key>>hash>>ready>>planned>>settled>>std::ws','key>>hash>>ready>>handoff179::mask>>handoff179::side>>std::ws')
country=edit(country,'&& std::getline(std::cin,path)){','&& std::getline(std::cin,path)){\n        handoff179::ready=true;')
country=edit(country,'ensure(sha(encoded())==planned,"plan hash mismatch");','ensure(!handoff179::ready,"no external review"); planned=sha(encoded());')
country=edit(country,'ensure(sha(encoded())==settled,"first settlement mismatch");','settled=sha(encoded());')
for name,src in [("country179.cpp",support+country),("filter179.cpp",joint)]:
    with (out/name).open("x",encoding="utf8",newline="\n") as f:
        f.write(src)
