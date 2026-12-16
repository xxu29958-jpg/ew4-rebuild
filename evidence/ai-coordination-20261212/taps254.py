"""A read-only observer of direct evaluation calls, built against the 253 tree."""
from pathlib import Path
import sys


def edit(s, mark, new):
    if s.count(mark)!=1:
        raise ValueError(mark)
    return s.replace(mark,new)


def build(src, path):
    path.mkdir(exist_ok=False)
    rules=src/"src/rules"
    old=(rules/"theater_forward_state.cpp").read_text("utf8")
    old=edit(old,"    AbstractTheaterWorld world;\n    world.land_components","""    tap254::facts=&board;
    AbstractTheaterWorld world;
    world.land_components""")
    old=edit(old,"    const int base_world_score = evaluate_abstract_world(world, defs, country, nation, tape);","""    tap254::opening=true;
    const int base_world_score = evaluate_abstract_world(world, defs, country, nation, tape);
    tap254::opening=false;""")
    old=edit(old,"        return static_cast<int>(std::lround(score_d.finish()));","""        const auto unrounded=score_d.finish();
        tap254::observe(world,unrounded);
        return static_cast<int>(std::lround(unrounded));""")
    (path/"theater_forward_state.cpp").write_text('#include "ledger254.hpp"\n'+old,"utf8",newline="\n")
    driver=(Path(__file__).parent/"order253.cpp").read_text("utf8")
    driver=edit(driver,"    counts={};","""    counts={};
    tap254::calls=0;
    tap254::eligible=0;
    tap254::facts=nullptr;""")
    driver=edit(driver,"        if(tick==1)emit();","""        if(tick==1) {
            std::cout<<"L "<<tap254::calls<<' '<<tap254::eligible<<'\\n';
            emit();
        }""")
    (path/"offers.cpp").write_text('#include "ledger254.hpp"\n'+driver,"utf8",newline="\n")


if __name__=="__main__":
    build(*map(Path,sys.argv[1:]))
