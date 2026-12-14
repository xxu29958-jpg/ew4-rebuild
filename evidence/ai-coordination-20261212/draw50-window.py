"""Generate an observer with a seat boundary. Supply the evidence directory and a fresh cpp path."""
from pathlib import Path
import sys
base=Path(sys.argv[1])
text=(base/'directive44.cpp').read_text(encoding='utf8')
assert text.count('        if (last_cut && tick==last_cut) return;')==1
text=text.replace('        if (last_cut && tick==last_cut) return;', '''        if (last_cut && tick==last_cut) return;
        if (g.turn.current_country>stop_after) {
            require(!g.ai.submitted && !g.ai.followup && !rejected, "Unsettled boundary");
            reason="seat_boundary";
            break;
        }''')
text=text.replace('    std::string reason;', '''    const int stop_after=std::stoi(output.stem().string());
    require(stop_after==1 || stop_after==27,"Unexpected seat boundary");
    std::string reason;''')
text=text.replace('    const int stop_after=', '    // Output file stem is the inclusive last seat. No extra decision at the boundary.\n    const int stop_after=')
text=text.replace('        nodes = trace.nodes_evaluated;', r'''        nodes = trace.nodes_evaluated;
        const auto* winner=trace.chosen();
        std::cerr<<"PLAN\t"<<trace.country<<'\t'<<trace.info_set_hash<<'\t'<<nodes<<'\t'
                 <<trace.adjudication_mode<<'\t'<<trace.adjudication_panel_draws<<'\t'
                 <<trace.chosen_candidate_id<<'\t'<<(winner?winner->total_score:0)<<'\n';
        if (winner) for(const auto& dir:winner->directives) {
            std::cerr<<"ORDER\t"<<trace.country<<'\t'<<dir.sector<<'\t'<<int(dir.mission)<<'\t'
                     <<dir.target<<'\t'<<dir.committed_round<<'\t'<<dir.reviewed_round;
            for (const auto id:dir.assigned_reserves)std::cerr<<'\t'<<id;
            std::cerr<<'\n';
        }''')
with Path(sys.argv[2]).open('x',encoding='utf8',newline='\n')as f:f.write(text)
