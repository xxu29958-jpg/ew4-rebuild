"""Inspect the opening roster without running any additional planning or response step."""
from pathlib import Path
import subprocess
import sys

root,d=map(Path,sys.argv[1:3])
here=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit
d.mkdir()
subprocess.run([sys.executable,"-B","-I","-S","-X","utf8",here/"record259.py",root,d/"old"],check=True)


def emit(name,content):
    with (d/name).open("x",encoding="utf8",newline="\n")as f:f.write(content)


for name in ("run.cpp","seen259.hpp"):
    emit(name,(d/"old"/name).read_text("utf8"))
q=(d/"old"/"sector.cpp").read_text("utf8")
q=edit(q,'            observation259::note("S",',r'''            for (int j=0;j<sec.summary.subfront_count;++j) {
                const auto k=static_cast<std::size_t>(j);
                const auto& s=sec.summary.subfronts[k];
                observation259::note("L",sec.summary.sector,j,s.own_strength,s.own_units,sec.subfront_isolated_units[k],
                    s.own_arms.avg_health_permille,s.supply_health,s.own_arms.siege_power,sec.summary.own_strength,
                    sec.land_own_strength,sec.has_naval_force);
                for(auto [id,power]:sec.subfront_own_unit_ids[k]) {
                    const auto u=std::find_if(sec_own_units.begin(),sec_own_units.end(),
                                               [&](const auto& unit){return unit.identity==id;});
                    if(u==sec_own_units.end() || u->strength!=power) throw std::logic_error("unknown actor");
                    const int special=int(u->equipment==OrdnanceId::gribeauval_carriage);
                    const bool land=u->transported || (u->category!=ArmyCategory::navy && u->category!=ArmyCategory::fort);
                    observation259::note("I",id,sec.summary.sector,j,power,std::max(u->max_strength,power),land,
                        int(u->category==ArmyCategory::artillery),int(u->category==ArmyCategory::navy),special,u->isolated);
                }
            }
            observation259::note("S",''')
emit("sector.cpp",q)
q=(d/"old"/"forward.cpp").read_text("utf8")
q=edit(q,"    const auto apply_support = ",'''    if (active) observation259::note("B",directives.size());
    const auto apply_support = ''')
q=edit(q,"            if(active && (dst->subfront_count==2 || (home && home->subfront_count==2)))",
       "            if(active)")
q=edit(q,'            apply_support(*dst, line, project_order(request, *dst, active).support);',r'''            observation259::note("P",request.sector,idx,project_order(request,*dst,active).support);
            apply_support(*dst, line, project_order(request, *dst, active).support);''')
q=edit(q,"    int commander_mod = 0;",r'''    if(active && observation259::open) {
        for(const auto& sec:world.sectors) if (!sec.player_owned){
            for(int j=0;j<sec.subfront_count;++j) {
                const auto& sub=sec.sim_subfronts[j];
                const auto& s=sub.state;
                observation259::note("Z",sec.sector,j,s.own_strength,s.own_units,sub.isolated_units,
                    s.own_arms.avg_health_permille,s.supply_health,s.own_arms.siege_power,sec.own_strength,
                    sec.land_own_strength,s.own_arms.unit_count);
            }
        }
        observation259::note("E");
    }
    int commander_mod = 0;''')
emit("forward.cpp",q)
