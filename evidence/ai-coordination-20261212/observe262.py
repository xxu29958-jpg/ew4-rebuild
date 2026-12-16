"""Add receipts for simulated actions and subsequent real opportunities to an isolated host replay."""
from pathlib import Path
import sys
import subprocess

src,d=map(Path,sys.argv[1:3])
prior=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(prior))
import readback254
from pulse254 import change

d.mkdir()
readback254.create(src,d/'observer')
subprocess.run([sys.executable,'-I','-B','-S','-X','utf8',prior/'transfer261.py',src,d/'coverage',prior],check=True)

def put(file,t):
    with (d/file).open("x",encoding="utf8",newline="\n") as f:f.write(t)


h=(prior/"readback254.hpp").read_text("utf8")
h=change(h,"void opportunity(const CombatSnapshot& b,const CombatDefinitions&,int seat,",
           "void opportunity(const CombatSnapshot& b,const CombatDefinitions& definitions,int seat,")
h=change(h,"        const auto f=obs.order.value_or(FrontOrder{});",
    """        observe262::check(b,definitions,seat,obs,action);
        const auto f=obs.order.value_or(FrontOrder{});""")
put("readback254.hpp",'#include "receipt262.hpp"\n'+h)

p=(d/'observer/readback.cpp').read_text('utf8')
p=change(p,'            require(argc==6,"Specify first and optional peer activation step");',r'''            require(argc==7,"Specify first and optional peer activation step, and a new output");
            require(!std::filesystem::exists(argv[6]),"Choose a new log");
            static std::ofstream checks262(argv[6]);
            require(checks262.good(),"Open receipts");
            observe262::stream=&checks262;''')
p=change(p,'        const auto before254=game.position.countries.at(seat254).resources;',
r'''        observe262::boundary(seat254,round254);
        observationMask259=audit253::mask!=0;
        const auto before254=game.position.countries.at(seat254).resources;''')
p=change(p,'    require(!has && game==expected,"Replayed authoritative state or random streams differ");',
r'''    if(observe262::stream){
        observe262::stream->flush();
        require(observe262::stream->good(),"Write receipts");
    }
    require(!has && game==expected,"Replayed authoritative state or random streams differ");''')
put("play.cpp","bool observationMask259=false;\n"+p)

o=(d/'observer/oep.cpp').read_text('utf8')
o=change(o,'    OepClusterDiagnostics local254;','    observe262::start();\n    OepClusterDiagnostics local254;')
o=change(o,'    readback254::sequence(ctx,best,n_units,country,position);',
'''    observe262::selected(ctx,best,position,vis,*diagnostics);
    readback254::sequence(ctx,best,n_units,country,position);''')
put("tactics.cpp",o)

t=(src/"src/rules/ai_oep_rollout.cpp").read_text('utf8')
t=change(t,"    Ply1SimMetrics m{};","    Ply1SimMetrics m{};\n    observe262::Review receipt262;")
t=change(t,"        if (act.kind == OepActionKind::wait) {",
r'''        auto& obs=receipt262.branches[u_slot];
        if(act.kind!=OepActionKind::wait) {
            obs.at=u.tile_idx;
            obs.panic=u.morale==-3;
            obs.zero=u.movement<=0;
            if(act.landing_idx>=0)obs.occupier=out_state.tiles[act.landing_idx].occupant_side;
            if(act.via_tile_idx>=0)obs.bypass=out_state.tiles[act.via_tile_idx].hostile_occupant();
            if(act.target_idx>=0)obs.attack=out_state.tiles[act.target_idx].occupant_side;
        }
        if (act.kind == OepActionKind::wait) {''')
t=change(t,"            ++m.illegal_wait_degrades;\n            continue;\n        }\n\n        if (act.kind == OepActionKind::move_only)",
"""            obs.phase=1;
            ++m.illegal_wait_degrades;
            continue;
        }

        if (act.kind == OepActionKind::move_only)""")
t=change(t,"                ++m.illegal_wait_degrades;\n            }\n            continue;",
"""                ++m.illegal_wait_degrades;
                obs.phase=2;
            } else obs.phase=5;
            continue;""")
t=change(t,"                ++m.illegal_wait_degrades;\n                continue;",
"                obs.phase=2;\n                ++m.illegal_wait_degrades;\n                continue;")
t=change(t,"            ++m.illegal_wait_degrades;\n            continue;\n        }\n        settle_strike(u_slot, act.target_idx);",
"""            obs.phase=act.kind==OepActionKind::attack_only?3:4;
            ++m.illegal_wait_degrades;
            continue;
        }
        obs.phase=6;
        settle_strike(u_slot, act.target_idx);""")
t=change(t,"                    (void)sim_execute_move(ctx, out_state, 1, u_slot, bopt.dest_idx);",
    "                    obs.follow=sim_execute_move(ctx, out_state, 1, u_slot, bopt.dest_idx)?2:-2;")
t=change(t,"                    if (bres.executed) {","                    obs.follow=bres.executed?1:-1;\n                    if (bres.executed) {")
t=change(t,"    return m;\n}","    observe262::count(receipt262,ctx,g,m,out_state);\n    return m;\n}")
put("rollout.cpp",'#include "receipt262.hpp"\n'+t)
