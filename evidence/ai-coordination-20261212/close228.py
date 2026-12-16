"""Add a one-seat end-of-turn observation to cuts227.py's output."""

from pathlib import Path
import sys

source, destination = map(Path, sys.argv[1:])
s = source.read_text("utf8")
marker = "    if (!output.empty()) {"
start = "        if (one_seat && !g.ai.submitted && g.turn.prompt==TurnPrompt::none) root=g;"
assert s.count(marker) == s.count(start) == 1
s = '#include "rules/unit_turn.hpp"\n' + s.replace(start, "        // Do not export further input snapshots.")
s = s.replace(
    marker,
    r"""    for (int turn=0;turn<=1;++turn) {
        const auto& view = turn ? b : original.state.position;
        for(int i=0;i<static_cast<int>(view.tiles.size());++i) {
            const auto& tile=view.tiles[i];
            if (!tile.unit || tile.force_country()!=initial_seat || !commands_unit(view,initial_seat,i)) continue;
            const auto& u=tile.unit.value();
            std::cerr<<"OBSERVED\t"<<turn<<'\t'<<initial_seat<<'\t'<<u.identity<<'\t'<<i<<'\t'
                     <<u.turns_isolated<<'\t'<<u.supply_cost<<'\t'<<supplied_movement(u,defs)<<'\t'
                     <<refreshed_movement(u,defs)<<'\t'<<u.strength<<'\n';
        }
    }
"""
    + marker,
)
destination.open("x", encoding="utf8", newline="\n").write(s)
