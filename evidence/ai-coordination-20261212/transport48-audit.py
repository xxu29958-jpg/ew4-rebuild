"""Prepare a targeted observer from directive44. Stop one tick after the last move in scope.

The original CSV and state are untouched. Only the selected pre-order checkpoints are saved.
Run at the repository root, passing an unused .cpp path.
"""
from pathlib import Path
import sys

s = Path('evidence/ai-coordination-20261212/directive44.cpp').read_text(encoding='utf8')


def splice(a, b, code):
    global s
    start = s.index(a)
    stop = s.index(b, start)
    s = s[:start] + code + s[stop:]


splice('// One handover', '#include "content/combat_catalog.hpp"', r'''// Check national availability and the actual payer separately at submission and immediately
// after movement. Never mutate the order or spend money from this observer.
#include "rules/card_action.hpp"
#include <set>
''')
s = s.replace('int first_cut, int last_cut)', 'const std::set<int>& cuts, int last_cut)')
splice('        if (tick==first_cut || tick==last_cut)', '            auto encoded=', r'''        if (cuts.contains(tick)) {
            // A previous unplayable card can still be pending at the start of a fresh plan.
            require(prompt==TurnPrompt::none && !g.ai.submitted,"Not a decision boundary");
''')
s = s.replace('        const auto ended=b.countries.at(seat).resources;', r'''        if (command && command->kind==AiCommandKind::move && command->card==46) {
            const auto& order=g.ai.followup;
            require(order && order->kind==AiCommandKind::card && order->card==46 &&
                    order->source==dst && order->target==dst && order->expected_unit==a.id,"Unbound transport");
            const auto tile=acted?dst:src;
            const auto& t=b.tiles.at(tile);
            require(t.unit && t.unit->identity==a.id, "Transport mover changed");
            const auto& c=b.countries.at(seat);
            const auto sector=card_sector(b,46,tile);
            const auto funds=sector_funds(b,seat,sector);
            const auto price=card_cost(defs,46,&t);
            const auto coord=defs.ai_ablation.operator_trial.coord_handoff(seat);
            const bool departs=!acted && march_leaves_directive(b,seat,src,dst,obs.target,coord);
            const auto availability=acted ? -2 : ai_production_availability(b,defs,seat).transport;
            std::cerr<<"quote\t"<<round<<'\t'<<tick<<'\t'<<seat<<'\t'<<a.id<<'\t'<<int(acted)
                     <<'\t'<<src<<'\t'<<dst<<'\t'<<obs.target<<'\t'<<obs.sector<<'\t'<<obs.mission
                     <<'\t'<<sector<<'\t'<<site_sector(b,dst)<<'\t'<<funds.money<<'\t'<<funds.industry
                     <<'\t'<<price.money<<'\t'<<price.industry<<'\t'<<c.resources.money<<'\t'<<c.resources.industry
                     <<'\t'<<c.card_cooldowns[46]<<'\t'<<availability<<'\t'<<can_place_card(b,defs,seat,46,tile)
                     <<'\t'<<can_afford_card(c,defs,46,&t)<<'\t'<<can_play_card(b,defs,seat,46,tile)
                     <<'\t'<<(acted?-1:int(departs))<<'\t'<<obs.planner<<'\t'<<obs.before<<'\t'<<obs.after
                     <<'\t'<<delegated<<'\n';
        }
        const auto ended=b.countries.at(seat).resources;''')
splice('    require(argc==3', '    const fs::path assets=', r'''    require(argc==5, "usage: audit assets input fresh-prefix planned-tick-list");
    std::set<int> cuts;
    std::ifstream file(argv[4]);
    for (int t; file>>t;) cuts.insert(t);
    require(!cuts.empty() && *cuts.begin()>0 && *cuts.rbegin()<5997,"Missing or invalid selection");
''')
s=s.replace('play(defs,id,argv[2],argc>=4 ? fs::path(argv[3]) : fs::path{},first,last);',
            'play(defs,id,argv[2],argv[3],cuts,*cuts.rbegin()+2);')
assert 'first_cut' not in s and 'const bool departs=' in s
with Path(sys.argv[1]).open('x',encoding='utf8',newline='\n') as dest:
    dest.write(s)
