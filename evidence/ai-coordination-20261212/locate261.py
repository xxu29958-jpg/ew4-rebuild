"""Site-specific observations. Extra route checks are never in a candidate binary or its cache."""
from pathlib import Path
import subprocess
import sys

root,d=map(Path,sys.argv[1:3])
here=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit
d.mkdir()
subprocess.run([sys.executable,"-B","-I","-S","-X","utf8",here/"record259.py",root,d/"seed",here],check=True)


def emit(name,content):
    with (d/name).open("x",encoding="utf8",newline="\n")as f:f.write(content)


src=root/'src/rules'
def old(s):return (d/"seed"/s).read_text('utf8')


head='#include "seen259.hpp"\n'
emit('seen259.hpp',old('seen259.hpp')+r'''
#include <map>
#include <tuple>
#include <array>
namespace observation259 {
using Site=std::tuple<std::string,int>;
struct Goal{int tile=-1,price=0,axis=-1;};
inline std::map<Site,Goal> pressure;
inline std::map<Site,int> links;
inline std::map<std::tuple<std::string,int,int>,std::pair<int,int>> corroboration;
}
''')
emit('run.cpp',old('run.cpp'))
t=(src/"theater_scsa.cpp").read_text("utf8")
t=edit(t,'            return cand;',r'''            if(observation259::open && sector_in.has_interrupted_link) {
                const int link=sector_in.interrupted_link_tile;
                observation259::links[{observation259::key,s}]=assign_cluster(link,true);
                observation259::note("K",s,link,assign_cluster(link,true),seed0,seed1,
                         forced_comp0,forced_comp1,cand.primary_subfront);
            }
            return cand;''')
emit('partition.cpp',head+t)

t=edit(old("sector.cpp"),'            observation259::note("S",',r'''            int where=-1;
            int price=0;
            for(const auto& city:sec_cities)if(city.tile==focus){
                price=city.value;
                for(int i=0;i<sec.summary.subfront_count;++i)
                    if(sec.summary.subfronts[static_cast<std::size_t>(i)].key_city_tile==focus)where=i;
            }
            const int expected=sec.has_interrupted_link ? (sec.summary.subfront_count==2?
                observation259::links.at({observation259::key,sec.summary.sector}):0):-1;
            if(sec.approaching_strength || sec.has_interrupted_link) {
                observation259::pressure[{observation259::key,sec.summary.sector}]={focus,price,where};
                const auto& fronts=sec.summary.subfronts;
                observation259::note("G",sec.summary.sector,focus,price,where,sec.interrupted_link_tile,
                    expected,int(fronts[0].suggested_mission==FrontMission::restore_supply),
                    int(fronts[1].suggested_mission==FrontMission::restore_supply),
                    fronts[0].own_units,fronts[1].own_units,sec.summary.own_strength,sec.isolated_units,
                    sec.subfront_isolated_units[0],sec.subfront_isolated_units[1]);
            }
            observation259::note("S",''')
emit("sector.cpp",t)

t=old('forward.cpp')
bound='const int stakes = s.approach_site.tile' in t
if bound:
    t=edit(t,'                score_d.add_product(-exposed, 80.0 + stakes);','                score_d.add_product(-exposed, 80.0 + s.key_city_value);')
    t=edit(t,'                dst->relief_strength = sat_add_int(dst->relief_strength, credit);','                dst->relief_strength = sat_add_int(dst->relief_strength, effective_add);')
t=edit(t,'        world.sectors.push_back(std::move(st));',r'''        if(observation259::open && CandidateDecision::active(country) && !s.summary.player_owned &&
                (s.approaching_strength||s.has_interrupted_link)) {
            observation259::note("W",st.sector,st.key_city_tile,st.key_city_value,st.approaching_strength,
                st.supply_cut,st.sim_subfronts[0].supply_cut,st.sim_subfronts[1].supply_cut,st.primary_subfront,
                st.interrupted_link_tile,st.initial_own_strength);
        }
        world.sectors.push_back(std::move(st));''')
t=edit(t,'                dst->relief_strength = sat_add_int(dst->relief_strength, effective_add);',r'''                dst->relief_strength = sat_add_int(dst->relief_strength, effective_add);
                if(observation259::open && active && !dst->player_owned && dst->approaching_strength) {
                    const int focus261=observation259::pressure.at({observation259::key,dst->sector}).tile;
                    const auto [iter261,new261]=observation259::corroboration.try_emplace(
                        std::tuple{observation259::key,res.tile,focus261},std::pair{-1,-1});
                    if(new261) {
                        ReachabilityCache probe(board,defs,visible,2);
                        iter261->second={probe.beyond_march_radius(res.tile,focus261),
                                         probe.reserve_arrival_turns(res.tile,focus261)};
                    }
                    observation259::note("A",dst->sector,focus261,dir.target,int(dir.mission),rid,res.tile,
                        res.strength,eta,effective_add,board.grid.distance(res.tile,focus261),iter261->second.first,
                        iter261->second.second,int(new261),dst->relief_strength);
                }''')
t=edit(t,'                score_d.add_product(-exposed, 80.0 + s.key_city_value);',r'''                if(observation259::open && CandidateDecision::active(country) && !s.player_owned) {
                    const auto subject=observation259::pressure.at({observation259::key,s.sector});
                    observation259::note("E",s.sector,subject.tile,subject.price,s.key_city_tile,s.key_city_value,
                        s.approaching_strength,s.initial_own_strength,s.home_thinned_amount,
                        s.relief_strength,cover,exposed>0,s.target_tile);
                }
                score_d.add_product(-exposed, 80.0 + s.key_city_value);''')
t=edit(t,'    // 1. Apply explicit cross-theater',r'''    observation259::note("B",directives.size());
    // 1. Apply explicit cross-theater''')
t=edit(t,'            sync_sector_totals_from_subfronts(*st);',r'''            sync_sector_totals_from_subfronts(*st);
            if(observation259::open && active && !st->player_owned &&
                    (st->interrupted_link_tile>=0 || dir.mission==FrontMission::restore_supply ||
                     st->approaching_strength))
                observation259::note("F",st->sector,st->interrupted_link_tile,
                    dir.mission==FrontMission::restore_supply,dir.target,st->supply_cut,
                    st->sim_subfronts[0].supply_cut,st->sim_subfronts[1].supply_cut,
                    st->relief_strength,st->home_thinned_amount,st->approaching_strength,
                    st->initial_own_strength,st->key_city_tile,st->key_city_value);''')
if bound:
    t=edit(t,'                score_d.add_product(-exposed, 80.0 + s.key_city_value);','                score_d.add_product(-exposed, 80.0 + stakes);')
    t=edit(t,'subject.price,s.key_city_tile,s.key_city_value,','subject.price,s.key_city_tile,stakes,')
    t=edit(t,'                dst->relief_strength = sat_add_int(dst->relief_strength, effective_add);',
           '                dst->relief_strength = sat_add_int(dst->relief_strength, credit);')
    t=edit(t,'int(new261),dst->relief_strength);','''int(new261),dst->relief_strength);
                    observation259::note("Q",dst->sector,rid,credit,reach_cache.beyond_march_radius(res.tile,focus261,1));''')
    t=edit(t,'st.interrupted_link_tile,st.initial_own_strength);','''st.interrupted_link_tile,st.initial_own_strength);
            observation259::note("O",st.sector,st.approach_site.tile,st.approach_site.value,
                                    st.interrupted_link_front);''')
emit('forward.cpp',t)
