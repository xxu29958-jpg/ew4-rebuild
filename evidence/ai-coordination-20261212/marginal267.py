"""Emit allocation receipts for decisions whose first orders actually changed."""
from pathlib import Path
import sys


def marginal(trace):
    hooks=r'''
#include "view267.hpp"
#include "search/results.hpp"

namespace ew4::search {
void record_event(rules::JointDecisionTrace&,const Trial& x) {
    std::fprintf(stderr,"V %d %d %d %d %d %d %d %d %d %d %d %d\n",
           int(x.phase),x.candidate,x.draw,x.before,x.after,x.limit,x.reused_depth,x.value,int(x.complete),
           x.shared_from,x.composed_leaves,x.reused_steps);
}
void record_event(rules::JointDecisionTrace&,const Panel& x) {
    std::fprintf(stderr,"B %d %d %d %d\n",int(x.phase),x.draw,x.size,int(x.complete));
}
} // namespace ew4::search
'''
    anchor='    ew4::search::run(model, limits, canonical_count, trace);'
    assert trace.count(anchor)==1
    return hooks+trace.replace(anchor,anchor+r'''
    for(const auto& option:trace.candidates) {
        auto p=risk_adjustment(initial,option);
        std::fprintf(stderr,"R %d %.17g %d %d %d\n",option.id,p.tail_weight,p.transition_cost,p.information,p.information_cap);
    }''')


def create(root):
    out=root/'diagnostic'
    with (out/'marginal.cpp').open('x',encoding='utf8',newline='\n')as file:
        file.write(marginal((out/'trace.cpp').read_text('utf8')))
    with (out/'marginal.in').open('x',encoding='utf8')as file:
        for line in (root.parent/'full265/inputs').read_text('utf8').splitlines():
            if line.split()[0]in ('alt119','alt201','alt104','alt454'):print(line,file=file)


if __name__=='__main__':
    create(Path(sys.argv[1]).resolve())
