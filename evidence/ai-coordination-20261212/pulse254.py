"""Isolate exactly one planning call before returning to the 253 policy."""
from pathlib import Path
import sys


def change(text, old, new):
    if text.count(old)!=1:
        raise ValueError(old)
    return text.replace(old,new)


def create(src, dst):
    dst.mkdir()
    code=(src/"src/rules/theater_forward_state.cpp").read_text("utf8")
    code=change(code,"if (ssf.single_transfer) score_d.add_claim(",
                "if (audit253::mask && ssf.single_transfer) score_d.add_claim(")
    (dst/"attribution.cpp").write_text('#include "echo253.hpp"\n'+code,"utf8",newline="\n")
    world=(src/"tools/playthrough.cpp").read_text("utf8")
    world=change(world,"        ++steps;\n        if (trace) trace->step",r"""        ++steps;
        audit253::tick=steps;
        audit253::mask=steps==1?pulse254:0;
        if (trace) trace->step""")
    world=change(world,"            if (trace) trace->ai_tick(tick,game.ai);",r"""            if(steps==1) require(planning,"Expected a planning cut");
            if (trace) trace->ai_tick(tick,game.ai);""")
    world=change(world,'        if (mode == "resume-world") {',r"""        if (mode == "resume-world") {
            require(argc==10 && (std::string_view(argv[9])=="0" || std::string_view(argv[9])=="1"),"Need pulse 0/1");
            pulse254=*argv[9]-'0';
            argc=9;""")
    (dst/"pulse254.cpp").write_text('#include "echo253.hpp"\nstatic int pulse254=0;\n'+world,"utf8",newline="\n")
    # Optional second intervention at a named eligible seat in the same round.
    # The second decision sees what actually happened after the first one.
    both=change(world,"audit253::mask=steps==1?pulse254:0;",
                "audit253::mask=steps==1?(pulse254&1):0;")
    both=change(both,'            const bool planning = !game.ai.submitted;',r"""            const bool planning = !game.ai.submitted;
            if (steps==1) start254=game.battle.round;
            if (planning && !hit254 && game.battle.round==start254 && acting_country==peer254) {
                require(record && !game.ai.followup && steps>1,"unexpected second intervention");
                record->checkpoint(game,catalog.definitions,"peer.ew4save");
                std::cout<<"H "<<steps<<" "<<acting_country<<'\n';
                audit253::mask=1;
                hit254=true;
            }""")
    both=change(both,r"""            require(argc==10 && (std::string_view(argv[9])=="0" || std::string_view(argv[9])=="1"),"Need pulse 0/1");
            pulse254=*argv[9]-'0';
            argc=9;""",r"""            require(argc==11 && (std::string_view(argv[9])=="2" || std::string_view(argv[9])=="3"),"Need pulse 2/3 and second seat");
            pulse254=*argv[9]-'0';
            peer254=read_decimal<int>(argv[10],"seat");
            argc=9;""")
    (dst/"both.cpp").write_text('#include "echo253.hpp"\nstatic int pulse254=0,peer254=-1,start254=-1;\nstatic bool hit254=false;\n'+both,
                                "utf8",newline="\n")


if __name__=="__main__":
    create(*map(Path,sys.argv[1:]))
