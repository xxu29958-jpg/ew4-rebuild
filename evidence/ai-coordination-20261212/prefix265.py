"""Generate a private diagnostic using only a complete national search."""
import sys
from pathlib import Path
if not __debug__:raise RuntimeError("assertions required")


def generate(root,drop):
    code=(root/'src/rules/theater_ismcts.cpp').read_text('utf8')
    anchor='    ew4::search::run(model, limits, canonical_count, trace);'
    probe=r'''
    const auto& winner=trace.screen_path;
    std::fprintf(stderr,"P %d %d %d %d %d %d %d %d", country, round, limits.__limit__,
                 trace.nodes_evaluated, int(trace.adjudicated.basis), trace.chosen_candidate_id,
                 int(trace.candidates.size()), winner.reference);
    for(const auto& c : winner.levels)
        std::fprintf(stderr," %d %d %d %d",c.value.value_or(0),c.support,c.ties,c.witness);
    std::fprintf(stderr,"\n");
    for(int slot : trace.adjudicated.slots) {
        const auto& c=trace.candidates.at(slot);
        std::fprintf(stderr,"C %d %d %d %d %d %d\n",slot,c.total_score,c.base_score,c.effective_visits,
                     c.nodes_evaluated,winner.reference<0?-1:theater_joint_detail::common_commitment_prefix(
                        theater_joint_detail::commitment_signature(trace.candidates.at(winner.reference)),
                        theater_joint_detail::commitment_signature(c)));
    }
    __drop__
'''
    # No change to candidates, costs, root, or ranking. Erase only non-root
    # annotations *after* committing the final slot to the search record.
    clear='for(std::size_t j=1;j<trace.screen_path.levels.size();++j) trace.screen_path.levels[j]={};'
    assert code.count(anchor)==1
    probe=probe.replace('limits.__limit__','config.max_node_budget').replace('__drop__',clear if drop else '')
    return '#include <cstdio>\n#include "rules/theater_commitment.hpp"\n'+code.replace(anchor,anchor+probe)


if __name__=='__main__':
    for remove in (False,True):
        with Path('measure%d.cpp'%remove).open('x',encoding='utf8',newline='\n')as f:
            f.write(generate(Path(sys.argv[1]),remove))
