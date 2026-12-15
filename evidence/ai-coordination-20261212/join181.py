"""Observe actor bindings without touching policy, lookup order, or billing."""
from pathlib import Path
import sys
here, repo, build = map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import install,edit
install(repo,here,build)
src = repo/'src/rules'
def save(name,text):
    with (build/name).open('x',encoding='utf8',newline='\n') as f:
        f.write(text)

save('actors181.hpp',r'''#pragma once
#include "hook145.hpp"
#include <fstream>
namespace actors181 {
inline std::string key;
inline std::ofstream out;
template<typename... Args> void write(const char *tag, const Args&... data) {
    if (!audit145::sink.armed) return;
    out << key << '\t' << audit145::sink.entries.size() << '\t' << tag;
    ((out << '\t' << data), ...);
    out << '\n';
}
}
''')
p=(build/'probe145.cpp').read_text(encoding='utf8')
p=edit(p,'    std::ofstream detail(argv[4]);',r'''    actors181::out.open(std::string(argv[4])+".actors");
    if(!actors181::out)return 4;
    std::ofstream detail(argv[4]);''')
p=edit(p,'        audit145::sink.start(budget,variant);', '''        actors181::key=key;
        audit145::sink.start(budget,variant);''')
p=edit(p,'        audit145::sink.armed=false;',r'''        for (const auto& c : t.candidates)
            actors181::write("B",c.id,c.counteraction_kind,c.counter_unit_id,c.counter_from_tile,c.counter_to_tile,
                             c.counter_eta_rounds,c.anticipated_counter.target_sector,c.total_score,c.counter_mitigation_bonus);
        audit145::sink.armed=false;''')
header='#include "actors181.hpp"\n'
save('probe181.cpp',header+p)
m=(src/'theater_forward_model.cpp').read_text(encoding='utf8')
at='    if (alternatives) alternatives->push_back(best);'
m=edit(m,at,at+r'''
    if (sec) actors181::write("Y", sec_id, sec->pre_reaction_own_strength, sec->own_strength,
                             sec->sim_subfronts[std::clamp(sec->primary_subfront,0,1)].pre_reaction_own_strength,
                             sec->sim_subfronts[std::clamp(sec->primary_subfront,0,1)].state.own_strength);
    actors181::write("H", sec_id, best.bound_unit_id, best.from_tile, sec ? sec->own_strength : -1,
                     reaction.response.kind, reaction.post_reaction_eval, nodes_evaluated,
                     config.max_node_budget, bool(alternatives));''')
at='        if (alternatives) alternatives->push_back(option);'
m=edit(m,at,r'''        actors181::write("C", sec_id, option.kind, option.bound_unit_id,option.from_tile,
                         option.to_tile,option.eta_rounds,option.post_counter_eval, best.post_counter_eval);
'''+at)
for role in ('lead_own','land_lead'):
    at=f'            const int eta = reach_cache.route(own_sec.{role}_tile, dst_tile).turns;'
    m=edit(m,at,at+f'''
            actors181::write("R", own_sec.sector, own_sec.{role}_unit_id, own_sec.{role}_tile, dst_tile, eta,
                             own_sec.own_strength, own_sec.land_own_strength);''')
save('model181.cpp',header+m)
f=(src/'theater_forward_state.cpp').read_text(encoding='utf8')
at='                    home->home_thinned_amount = sat_add_int(home->home_thinned_amount, res.strength);'
f=edit(f,at,at+r'''
                    actors181::write("D", home->sector, dst->sector, rid, res.tile, res.strength, eta,
                                     home->lead_own_unit_id, home->land_lead_unit_id,
                                     home->own_strength, home->land_own_strength);''')
at='    const int base_world_score = evaluate_abstract_world(world, defs, country, nation);'
f=edit(f,at,at+r'''
    for (const auto& sector : world.sectors) {
        if (sector.home_thinned_amount <= 0) continue;
        actors181::write("A", sector.sector, sector.lead_own_unit_id, sector.lead_own_tile,
                         sector.land_lead_unit_id, sector.land_lead_tile, sector.own_strength, sector.land_own_strength);
    }''')
save('state181.cpp',header+f)
