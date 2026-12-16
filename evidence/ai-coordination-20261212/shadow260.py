"""Temporary adapter only. Switch between frozen physical and reassigned opening rosters."""
from pathlib import Path
import subprocess
import sys

root,d=map(Path,sys.argv[1:3])
here=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit
d.mkdir()
subprocess.run([sys.executable,"-B","-I","-S","-X","utf8",Path(__file__).resolve().parent/"population260.py",root,d/"old",here],check=True)


def emit(name,content):
    with (d/name).open("x",encoding="utf8",newline="\n")as f:f.write(content)


def model(q):
    q=edit(q,"    const bool separate_capacity = active && track_source;",r'''    const bool separate_capacity = active && track_source;
    using Position260=std::pair<int,int>;
    std::map<Position260,algorithms::Roster> membership260;
    if(separate_capacity && readout260) {
        for(const auto& area:world.sectors) {
            if (area.player_owned || !area.own_fronts)continue;
            for(auto j=0;j<area.subfront_count;++j) {
                auto& pop=membership260[{area.sector,j}];
                for (auto [id,amount]:(*area.own_fronts)[j]) {
                    const auto items=area.local_roster.units;
                    const auto i=std::find_if(items.begin(),items.end(),[id](const auto& u){return u.identity==id;});
                    if(i==items.end() || i->strength!=amount ||
                       !pop.include({amount,std::max(i->max_strength,amount),i->isolated}))
                        throw std::logic_error("roster");
                }
            }
        }
    }''')
    q=edit(q,"            if (res.home_sector != dir.sector) {",r'''            if(separate_capacity && readout260 && home &&
                    (res.home_sector!=dir.sector || source_front!=pri_idx)){
                const auto& origin=board.tiles[res.tile].unit;
                if(!origin || origin->identity!=rid || origin->strength!=res.strength ||
                    !algorithms::move_member(membership260.at({res.home_sector,source_front}),
                        membership260.at({dir.sector,pri_idx}),
                        {res.strength,std::max(origin->maximum_strength,res.strength),origin->turns_isolated>0}))
                    throw std::logic_error("assignment");
            }
            if (res.home_sector != dir.sector) {''')
    q=edit(q,"            ssf.initial_own_strength = ssf.state.own_strength;\n        }\n    }",r'''            ssf.initial_own_strength = ssf.state.own_strength;
            if(separate_capacity && readout260 && !sec_st.player_owned){
                const auto& pop=membership260.at({sec_st.sector,k});
                auto& item=ssf.state;
                auto& arms=item.own_arms;
                if(readout260 & 1)
                    arms.avg_health_permille=std::max(100,algorithms::per_thousand(pop.current,pop.maximum).value_or(1000));
                if(readout260 & 2){
                    item.own_units=arms.unit_count=pop.members;
                    ssf.isolated_units=pop.flagged;
                }
                if(readout260 & 4)
                    item.supply_health=100-static_cast<int>(80LL*pop.flagged/std::max(1,pop.members));
            }
        }
    }''')
    return '#include "algorithms/cohort.hpp"\n#include <stdexcept>\nextern int readout260;\n'+q


if len(sys.argv)<=4:
    for name in ("seen259.hpp","sector.cpp"):
        emit(name,(d/"old"/name).read_text("utf8"))
    q=(d/"old"/"run.cpp").read_text("utf8")
    q=edit(q,"if(argc!=3","if(argc!=4")
    q=edit(q,"    observation259::rows.open(argv[2]);","    readout260=std::stoi(argv[3]);\n    observation259::rows.open(argv[2]);")
    emit("run.cpp","int readout260=0;\n"+q)
    emit("forward.cpp",model((d/"old"/"forward.cpp").read_text("utf8")))
else:
    # Use the same one-decision protocol as 259, with the 260 eligibility
    # correction applied in both arms.
    subprocess.run([sys.executable,"-B","-I","-S","-X","utf8",here/"track259.py",root,d/"pair",here],check=True)
    q=(d/"pair"/"duel.cpp").read_text("utf8")
    q=edit(q,'        observationMask259=variant259==2 || (variant259==1 && steps==1);',r'''        observationMask259=variant259==2 || (variant259==1 && steps==1);
        readout260=observationMask259?profileMask260:0;''')
    q=edit(q,'            require(argc==10,"Need a mode");',r'''            require(argc==11,"Need a mode and a mask");
            profileMask260=read_decimal<int>(argv[10],"profile");''')
    emit("duel.cpp","int readout260=0,profileMask260=0;\n"+q)
    emit("forward.cpp",model((root/"src/rules/theater_forward_state.cpp").read_text("utf8")))
