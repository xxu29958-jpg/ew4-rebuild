from pathlib import Path
import sys
root,scratch=map(Path, sys.argv[1:3])
data=(root/'directive44.cpp').read_text(encoding='utf8')
data=data.replace('#include <fstream>', '#include <fstream>\n#include <set>\n#include "rules/ai_tactics.hpp"')
data=data.replace('    std::string reason;',r'''    std::string reason;
    std::set<std::uint64_t> captured;
    const std::set<std::uint64_t> selected{196,349,379,544,616,469};
    const bool second=round==32;''')
data=data.replace('        if (last_cut && tick==last_cut) return;',r'''        if (last_cut && tick==last_cut) return;
        if(second && !first_cut && g.turn.current_country>27 && !g.ai.submitted && !g.ai.followup) {
            std::cerr<<"STOP\t"<<tick<<'\t'<<queued<<'\t'<<settled<<'\t'<<rejected<<'\t'<<reviews<<'\n';
            require(queued==settled && !rejected && !g.ai.submitted, "pending at stop");
            return;
        }''')
data=data.replace('        if (tick==first_cut || tick==last_cut) {',r'''        std::cerr<<"P\t"<<tick<<'\t'<<seat<<'\n';
        bool selected_tick=false;
        if(!first_cut && prompt==TurnPrompt::none && !g.ai.submitted && !g.ai.followup) {
            if(const auto next=first_ai_unit(b,seat)){
                const auto& u=b.tiles.at(next->source).unit.value();
                if(selected.contains(u.identity) && u.movement>0 && captured.insert(u.identity).second) {
                    selected_tick=true;
                    std::cerr<<"CUT\t"<<tick<<'\t'<<seat<<'\t'<<u.identity<<'\t'<<next->source<<'\n';
                }
            }
        }
        if (selected_tick || tick==first_cut || tick==last_cut) {''')
assert data.count('CUT\\t')==1 and data.count('const bool second')==1
with (scratch/'window.cpp').open('x',encoding='utf8',newline='\n')as f:f.write(data)
