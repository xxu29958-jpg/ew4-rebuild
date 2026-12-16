"""Add synchronized host-only receipts to authoritative recorded playback."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from pulse254 import change


def create(src, dst):
    dst.mkdir()
    o=(src/"src/rules/ai_oep_tactics.cpp").read_text("utf8")
    marker="    if (diagnostics) *diagnostics = OepClusterDiagnostics{};"
    o=change(o, marker, """    OepClusterDiagnostics local254;
    if (!diagnostics) diagnostics=&local254;
    readback254::End end254{*diagnostics,country};
"""+marker)
    marker="    // Count non-wait actions in winning genome."
    o=change(o,marker,"    readback254::sequence(ctx,best,n_units,country,position);\n"+marker)
    p=(src/"tools/playthrough.cpp").read_text("utf8")
    marker='        if (mode == "replay-observation") {'
    p=change(p,marker,marker+r"""
            require(argc==6,"Specify first and optional peer activation step");
            readback254::arm=std::stoi(argv[4]);
            readback254::peer=std::stoi(argv[5]);
            readback254::live=true;
            decision_observer=&readback254::observer;
            argc=4;""")
    marker="    for (int i=1; i<=total; ++i) try {"
    p=change(p,marker,r"""    std::vector<int> sites254;
    for(int site;std::cin>>site;)sites254.push_back(site);
    std::map<int,int> old254;
    int last254=-1;
    const auto observe254=[&](int step254) {
        const auto& b=game.position;
        for(const auto tile:sites254) {
            const auto& t=b.tiles.at(tile);
            const auto owner=t.country.value_or(-1);
            if(game.battle.round!=last254 || old254[tile]!=owner) {
                std::cout<<"L "<<step254<<' '<<game.battle.round<<' '<<tile<<' '<<owner
                         <<' '<<(t.construction?t.construction->type:-1);
                for(const auto& [actor,_]:b.countries)
                    if(owner>=0 && (actor==owner || countries_allied(b,actor,owner)))std::cout<<' '<<actor;
                std::cout<<'\n';
                old254[tile]=owner;
            }
        }
        last254=game.battle.round;
    };
    observe254(0);
"""+marker+r"""
        audit253::tick=i;
        audit253::mask=((i==1 && readback254::arm) || readback254::peer==i)?1:0;
        if(audit253::mask)require(game.turn.prompt==TurnPrompt::none && !game.ai.submitted &&
                        !game.ai.followup && computer_turn(game.position,game.turn.current_country),"Planning cut lost");
        const auto round254=game.battle.round;
        const auto seat254=game.turn.current_country;
        const auto before254=game.position.countries.at(seat254).resources;
        const auto unit254=has && step==i?readback254::id(game.position,command.source):0;
        const auto old_dirs254=game.position.countries.at(seat254).theater_directives;""")
    marker="        if (recorded) {\n            has = next();"
    p=change(p,marker,r"""        observe254(i);
        const auto& nation254=game.position.countries.at(seat254);
        const auto& after254=nation254.resources;
        if(old_dirs254!=nation254.theater_directives){
            std::cout<<"M "<<i<<' '<<seat254<<' '<<nation254.theater_directives.size()<<'\n';
            for(const auto& [_,d]:nation254.theater_directives)readback254::report("H",seat254,d);
        }
        if(recorded || before254!=after254)
            std::cout<<"C "<<i<<' '<<round254<<' '<<seat254<<' '<<recorded<<' '<<unit254<<' '
                     <<before254.money<<' '<<before254.industry<<' '<<before254.food<<' '
                     <<after254.money<<' '<<after254.industry<<' '<<after254.food<<'\n';
"""+marker)
    for file,text in (("readback.cpp",p),("oep.cpp",o)):
        (dst/file).write_text('#include "readback254.hpp"\n'+text,"utf8",newline="\n")


if __name__=="__main__":
    create(*map(Path,sys.argv[1:]))
