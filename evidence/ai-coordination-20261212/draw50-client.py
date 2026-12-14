"""Add the chosen directives to a generated diversity45-route.cpp, without changing the turn."""
from pathlib import Path
import sys
s=Path(sys.argv[1]).read_text(encoding='utf8')
mark='        nodes = trace.nodes_evaluated;'
assert s.count(mark)==1 and 'Inspect the AI handover' in s
s=s.replace(mark,mark+r"""
        const auto* chosen=trace.chosen();
        std::cerr<<"REVIEW\t"<<trace.round<<'\t'<<trace.country<<'\t'<<trace.info_set_hash<<'\t'
                 <<nodes<<'\t'<<trace.candidates.size()<<'\t'<<trace.surge_admitted<<'\t'
                 <<trace.chosen_candidate_id<<'\t'<<(chosen?chosen->label:"-")<<'\t'
                 <<(chosen?chosen->total_score:0)<<'\t'<<trace.adjudication_panel_draws<<'\n';
        if (chosen) for(const auto& order:chosen->directives) {
            std::cerr<<"DIRECTIVE\t"<<trace.round<<'\t'<<trace.country<<'\t'<<order.sector<<'\t'
                     <<int(order.mission)<<'\t'<<order.target<<'\t'<<order.priority<<'\t'
                     <<order.budget_floor.money<<'\t'<<order.budget_floor.industry<<'\t'
                     <<order.committed_round<<'\t'<<order.reviewed_round<<'\t';
            for(auto id:order.assigned_reserves)std::cerr<<id<<',';
            std::cerr<<'\n';
        }""")
with Path(sys.argv[2]).open('x',encoding='utf8',newline='\n')as f:f.write(s)
