"""Build a fresh sight and price both implementations with the same pre-action state."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make269 import insert,driver


def create(src,d):
    d.mkdir()
    t=(src/'src/rules/ai_plan.cpp').read_text('utf8')
    t=insert(t,'        tls_cache.pending.read(position, definitions, country);',
             '        ++ledger269::pulse;\n        ledger269::old_view=true;\n')
    t=insert(t,'            tls_cache.visible = tls_cache.pending.expand();',
             '            ledger269::old_view=false;\n')
    t=insert(t,'        vis = tls_cache.visible;',b=r'''
        ledger270::test(position,definitions,country,battle.round,ledger269::old_view,tls_cache.sight,
                        tls_cache.pending,vis_key,tls_cache.visible,sight_fingerprint);
''')
    t=insert(t,'            const std::uint64_t bkey =',
             '            ledger269::old_belief=true;\n')
    t=insert(t,'                tls_cache.belief = build_theater_belief_state(position, definitions, battle, country, vis);',
             '                ledger269::old_belief=false;\n')
    t=insert(t,'            call_belief_ptr = &tls_cache.belief;',b=r'''
            const bool same270=ledger269::content(tls_cache.belief)==ledger269::content(
                    build_theater_belief_state(position,definitions,battle,country,vis));
            std::fprintf(stderr,"B %d %d %d\n",ledger269::pulse,int(ledger269::old_belief),int(same270));
''')
    (d/'work.cpp').write_text('#include "read270.hpp"\n'+t,'utf8',newline='\n')
    v=insert(driver(),'        tick=0;',b=r'''
        std::fprintf(stderr,"@ %s\n",key.c_str());''')
    (d/'start.cpp').write_text(v,'utf8',newline='\n')
    f=(src/'src/rules/theater_ismcts.cpp').read_text('utf8')
    f=insert(f,'    ew4::search::run(model, limits, canonical_count, trace);',
        b='\n    audit266::decisions(trace,country,round,config.max_node_budget);')
    (d/'trace.cpp').write_text('#include "observe266.hpp"\n'+f,'utf8',newline='\n')


if __name__=='__main__':create(Path(sys.argv[1]),Path(sys.argv[2]))
