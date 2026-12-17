"""Replay actual incoming states. Audit reused views and beliefs independently."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from driver265 import driver


def insert(s,key,a='',b=''):
    if s.count(key)!=1:raise ValueError(key)
    return s.replace(key,a+key+b)


def create(src,d):
    d.mkdir()
    body=(src/'src/rules/ai_plan.cpp').read_text('utf8')
    body=insert(body,'    h = tls_ai_plan_cache.geography.append(h, position.geographic_sectors);',
        '    const auto seed269=h;\n',
        '\n    ledger269::projection(position.geographic_sectors,seed269,h);')
    body=insert(body,'        vis_key = compute_visibility_cache_key(position, definitions, country);',
        '        ++ledger269::pulse;\n        ledger269::old_view=true;\n')
    body=insert(body,'            tls_cache.visible = compute_theater_visibility(position, definitions, country);',
        '            ledger269::old_view=false;\n')
    body=insert(body,'        vis = tls_cache.visible;',b=r'''
        const bool same269=!ledger269::old_view||tls_cache.visible==compute_theater_visibility(position,definitions,country);
        std::fprintf(stderr,"S %d %d %d %d %d\n",ledger269::pulse,country,battle.round,int(ledger269::old_view),int(same269));
''')
    body=insert(body,'            const std::uint64_t bkey =',
        '            ledger269::old_belief=true;\n')
    body=insert(body,'                tls_cache.belief = build_theater_belief_state(position, definitions, battle, country, vis);',
        '                ledger269::old_belief=false;\n')
    body=insert(body,'            call_belief_ptr = &tls_cache.belief;',b=r'''
            const bool fresh269=!ledger269::old_belief||
                ledger269::content(tls_cache.belief)==ledger269::content(
                    build_theater_belief_state(position,definitions,battle,country,vis));
            std::fprintf(stderr,"B %d %d %d\n",ledger269::pulse,int(ledger269::old_belief),int(fresh269));
''')
    (d/'work.cpp').write_text('#include "read269.hpp"\n'+body,'utf8',newline='\n')
    code=insert(driver(),'        tick=0;',b=r'''
        std::fprintf(stderr,"@ %s\n",key.c_str());''')
    (d/'start.cpp').write_text(code,'utf8',newline='\n')
    trace=(src/'src/rules/theater_ismcts.cpp').read_text('utf8')
    trace=insert(trace,'    ew4::search::run(model, limits, canonical_count, trace);',
        b='\n    audit266::decisions(trace,country,round,config.max_node_budget);')
    (d/'trace.cpp').write_text('#include "observe266.hpp"\n'+trace,'utf8',newline='\n')


if __name__=='__main__':create(Path(sys.argv[1]),Path(sys.argv[2]))
