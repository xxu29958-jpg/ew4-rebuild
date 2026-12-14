from pathlib import Path
import sys
q=Path(sys.argv[1])
s=Path('src/rules/ai_front_economy.cpp').read_text(encoding='utf8')
a=s.index('std::optional<AiPlan> front_recruitment(')
head,s=s[:a],s[a:]
def before(mark,line):
 global s
 assert s.count(mark)==1,mark
 s=s.replace(mark,line+'\n'+mark)
before('    if (nation.morale_pressure > 0 || next_food < upkeep)', '    ++seen53;')
before('    std::vector<std::uint8_t> local_vis;', '    cap53=sustainable_import_cap;')
before('        if (stationed >= 4 && nearby_enemy == 0)', '        if(tile==14456 || tile==14029) { ++offer53; slack53=nearby_enemy>0?12:0; guard53=stationed; }')
before('            const auto& cdef = defs.cards.at(card);','            if(tile==14456 || tile==14029)++can53;')
before('            const auto price = card_cost(defs, card, &t);','            if(tile==14456 || tile==14029)++pass53;')
with (q/'front53.cpp').open('x',encoding='utf8',newline='\n')as f:
 f.write('int seen53=0,cap53=0,slack53=0,offer53=0,can53=0,pass53=0,guard53=0;\n'+head+s)
