"""Observe redirected attacks, record the visible input and optionally apply it."""
from pathlib import Path
import sys
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from generate266 import observe
from driver265 import driver


def change(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)


def create(src,out):
    observe(src,out,True)
    geom=(src/'src/rules/theater_scsa_geometry.cpp').read_text('utf8')
    geom=change(geom,'        if (entry.country == country && entry.origin == origin && entry.target == target) return entry.value;',
        '''        ++audit267::compares;
        if (entry.country == country && entry.origin == origin && entry.target == target) {
            audit267::hit=true;
            return entry.value;
        }''')
    anchor='    const auto value = measure_approach(board_, defs_, country, visible_, origin, target, target,'
    geom=change(geom,anchor,'    audit267::tiles(board_,defs_,visible_,country,origin,target);\n'+anchor)
    anchor='            const int cur_d = board.grid.distance(cur, corridor_to);'
    geom=change(geom,anchor,'            if (audit267::active) ++audit267::steps;\n'+anchor)
    for tile in ('best_next','corridor_to'):
        anchor='choke += chokepoint_value(board, defs, '+tile+');'
        geom=change(geom,anchor,'if (audit267::active) ++audit267::narrow;\n                '+anchor)
    (out/'terrain.cpp').write_text('#include "view267.hpp"\n'+geom,'utf8',newline='\n')
    f=out/'theater_forward_state.cpp'
    s=f.read_text('utf8')
    anchor='        if (has_target && dir.mission == FrontMission::advance) {'
    s=change(s,anchor,anchor+r'''
            std::fprintf(stderr,"T %d %d %d %d %d %d %d %d\n",country,battle_round,dir.sector,pri_idx,
                pri_ssf.state.target_tile,dir.target,pri_ssf.state.approach_origin,int(world.sampled));''')
    anchor='                    const auto axis = reach_cache.approach(country, pri_ssf.state.approach_origin, dir.target);'
    s=change(s,anchor,'                    audit267::begin();\n'+anchor+r'''
                    audit267::active=false;
                    const auto& g=pri_ssf.state.geometry;
                    std::fprintf(stderr,"A %d %d %d %d %d %d %d %d %d %d\n",audit267::sequence,
                        int(audit267::hit),audit267::steps,audit267::narrow,audit267::compares,
                        g.corridor_chokepoint_score,g.approach_width,axis.corridor_chokepoint_score,axis.approach_width,
                        int(audit267::apply));
                    if (audit267::apply) {''')
    anchor='                    pri_ssf.state.geometry.approach_width = axis.approach_width;'
    s=change(s,anchor,anchor+'\n                    }')
    f.write_text('#include "view267.hpp"\n'+s,'utf8',newline='\n')
    for name,text in [('single',driver()),('world',(src/'tools/playthrough.cpp').read_text('utf8'))]:
        main=text.index('int main(')
        pos=text.index('{',main)+1
        text=text[:pos]+'''
        if(argc<2)return 2;
        if(std::string_view(argv[argc-1])=="take")audit267::apply=true;
        else if(std::string_view(argv[argc-1])!="keep")return 2;
        --argc;
'''+text[pos:]
        (out/(name+'.cpp')).write_text('#include "view267.hpp"\n'+text,'utf8',newline='\n')


if __name__=='__main__':
    create(Path(sys.argv[1]),Path(sys.argv[2]))
