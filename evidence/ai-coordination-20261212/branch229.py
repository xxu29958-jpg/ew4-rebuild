"""Add focused before/after observations without affecting play or supplies."""

from pathlib import Path
import sys

source, dest = map(Path, sys.argv[1:])
code = source.read_text("utf8")


def sub(old, new):
    global code
    if code.count(old) != 1:
        raise ValueError(old)
    code = code.replace(old, new)


sub("bool one_seat=true;", "bool one_seat=true;\nint sector, site, original_tile;")
sub(
    "    for (;;) {",
    r"""    const auto first=at(b,defs,original_tile);
    require(first.id && first.owner==initial_seat,"Unknown supported formation");
    auto frame = [&](const char* tag) {
        const auto& country=b.countries.at(initial_seat);
        const auto directives=country.theater_directives.find(sector);
        std::cerr<<"FOCUS\t"<<tag<<'\t'<<tick<<'\t'<<initial_seat<<'\t'<<sector<<'\t'<<site<<'\t'<<first.id;
        if(directives!=country.theater_directives.end()){
            const auto& d=directives->second;
            std::cerr<<'\t'<<int(d.mission)<<'\t'<<d.target<<'\t'<<d.committed_round<<'\t'<<d.reviewed_round;
            for(auto id:d.assigned_reserves)std::cerr<<'\t'<<id;
        }
        std::cerr<<'\n';
        for(int i=0;i<b.grid.tile_count();++i){
            const auto& t=b.tiles[i];
            if(!t.unit && i!=site)continue;
            if(i==site || t.unit->identity==first.id || b.grid.distance(i,site)<=4 ||
                    (directives!=country.theater_directives.end() &&
                        std::ranges::find(directives->second.assigned_reserves,t.unit->identity)
                           !=directives->second.assigned_reserves.end())) {
                const auto x=at(b,defs,i);
                std::cerr<<"NEAR\t"<<tag<<'\t'<<i<<'\t'<<x.host<<'\t'<<x.owner<<'\t'<<x.id<<'\t'<<x.hp
                         <<'\t'<<(t.unit?t.unit->turns_isolated:-1)<<'\t'<<(t.unit?t.unit->supply_cost:-1)
                         <<'\t'<<(t.unit?t.unit->movement:-1)<<'\t'<<(t.unit?t.unit->command_sector:-1)
                         <<'\t'<<b.grid.distance(i,site)<<'\n';
            }
        }
    };
    frame("initial");
    bool left=false;
    for (;;) {""",
)
sub(
    "        reviews+=w.reviewed;",
    r"""        reviews+=w.reviewed;
        if(tick==1)frame("first");
        if(!left && initial_seat!=g.turn.current_country) {
            frame("leave");
            left=true;
        }""",
)
sub(
    '    require(!last_cut, "Handover ended before cut");',
    '    frame("stop");\n    require(!last_cut, "Handover ended before cut");',
)
sub(
    'require(argc==5,"assets checkpoint output seat|handover");',
    r"""require(argc==5,"assets checkpoint output sector,site,formation");
    char c1,c2;
    std::istringstream l(argv[4]);
    require(bool(l>>sector>>c1>>site>>c2>>original_tile) && c1==',' && c2==',' && l.eof(),"focus");""",
)
sub('one_seat=std::string(argv[4])=="seat";', "one_seat=false;")
sub('    require(one_seat || std::string(argv[4])=="handover","mode");', "")
dest.open("x", encoding="utf8", newline="\n").write("#include <algorithm>\n" + code)
