"""Generate isolated observers, keeping the gate and the controller decisions intact."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from driver265 import driver
from marginal267 import marginal


def change(text,anchor,next):
    if text.count(anchor)!=1:raise ValueError(anchor)
    return text.replace(anchor,next)


def write(root,d):
    d.mkdir()
    trace=(root/'src/rules/theater_ismcts.cpp').read_text('utf8')
    key='    ew4::search::run(model, limits, canonical_count, trace);'
    trace=change(trace,key,key+'\n    audit266::decisions(trace,country,round,config.max_node_budget);')
    trace=marginal(trace)
    trace=change(trace,key,r'''
    audit268::sight('N',board,country,visible);
    for(const auto& line:sectors){
        const auto& summary=line.summary;
        const auto* opening=initial.find(summary.sector);
        if(!opening)continue;
        std::fprintf(stderr,"L %d %d %d %d %d %d %d %d %d\n",summary.sector,opening->intel_confidence,
                     summary.enemy_threat,summary.estimated_enemy_threat,line.unobserved_site_strength,
                     line.observed_enemy_strength,line.hidden_stddev,line.recon_uncertainty,summary.intel_confidence);
    }
'''+key)
    key='        auto p=risk_adjustment(initial,option);'
    trace=change(trace,key,key+r'''
        for(const auto& order:option.directives){
            const auto* st=initial.find(order.sector);
            const bool active=st&&(!order.assigned_reserves.empty()||order.mission==FrontMission::advance);
            const int grant=active?(100-st->intel_confidence)/10:0;
            std::fprintf(stderr,"I %d %d %d %d %d %zu %d %d %d\n",option.id,order.sector,
                     int(order.mission),order.target,int(active),order.assigned_reserves.size(),grant,
                     int(order.mission==FrontMission::advance),
                     int(is_tile_directly_visible(board,visible,order.target)));
        }''')
    source=(root/'src/rules/ai_plan.cpp').read_text('utf8')
    key='    std::optional<TheaterBeliefState> local_belief_cache;'
    source=change(source,key,"    audit268::sight('M',position,country,vis);\n"+key)
    key='        if (call_belief_ptr != nullptr) return call_belief_ptr;'
    source=change(source,key,key+r'''
        if (audit268::opened) std::fprintf(stderr,"K %d %d\n",audit268::tick,country);''')
    code=driver()
    key='        tick=0;'
    code=change(code,key,key+'\n        audit268::start(seat,key);')
    key='            const auto before=digest(random_state(g));'
    code=change(code,key,'            audit268::tick=tick;\n'+key)
    key='        std::cout<<"= "<<tick'
    code=change(code,key,r'''        if(audit268::opened){
            audit268::tick=tick;
            const auto final=compute_theater_visibility(g.position,d,seat);
            audit268::sight('E',g.position,seat,final);
        }
'''+key)
    for name,body in [('controller',code),('trace',trace),('planner',source)]:
        (d/(name+'.cpp')).write_text('#include "watch268.hpp"\n'+body,'utf8',newline='\n')


if __name__=='__main__':write(Path(sys.argv[1]),Path(sys.argv[2]))
