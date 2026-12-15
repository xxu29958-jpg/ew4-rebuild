from pathlib import Path
import sys
src=Path('src/rules/theater_ismcts.cpp').read_text(encoding='utf8')
out=Path(sys.argv[1])
def change(l,r):
 global src
 assert src.count(l)==1,l
 src=src.replace(l,r)
src='''#include <map>
#include <vector>
#include <utility>
extern int sw_a,sw_b;
extern std::map<int,std::vector<int>> costs, threats, bases, final, suspects;
extern int phase;
''' + src
change('return sample_belief_determinization(board, belief, state, index);',
       'return sample_belief_determinization(board, belief, state, index==sw_a?sw_b:(index==sw_b?sw_a:index));')
change('return simulate_friendly_action_on_world(board, defs, round, country, visible, state, reserves,',
       'auto output = simulate_friendly_action_on_world(board, defs, round, country, visible, state, reserves,')
change('by_id, routes, config, c, log);','''by_id, routes, config, c, log);
        costs[c.id].push_back(c.switch_penalty);
        threats[c.id].push_back(state.sectors.at(0).enemy_strength);
        bases[c.id].push_back(output.second);
        suspects[c.id].push_back(state.sectors.at(0).city_threatened ? 1 : 0);
        phase=initial.sectors.at(0).city_threatened ? initial.sectors.at(0).enemy_strength:-initial.sectors.at(0).enemy_strength;
        return output;''')
change('return search::summarize_risk(values, risk_adjustment(initial, c));','''final[c.id] = values;
        return search::summarize_risk(values, risk_adjustment(initial, c));''')
out.open('x',encoding='utf8',newline='\n').write(src)
