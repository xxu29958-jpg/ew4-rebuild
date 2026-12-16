"""Measure endpoint consistency on a separate checkout; no decisions on observations."""
from pathlib import Path
import sys


def change(text,before,after):
    if text.count(before)!=1:
        raise ValueError(before)
    return text.replace(before,after)


def create(root, dest):
    p=(root/"src/rules/theater_forward_model.cpp").read_text("utf8")
    marker="                        auto& ossf = other.sim_subfronts[static_cast<std::size_t>(opri)];"
    p=change(p,marker,marker+r"""
                        ++audit253::counts[0];
                        const auto& square=board.tiles.at(push_to);
                        const auto owner=square.country.value_or(-1);
                        std::cout<<"X "<<country<<' '<<other.sector<<' '<<int(other.mission)<<' '<<int(ossf.mission)
                         <<' '<<other.target_tile<<' '<<other.key_city_tile<<' '<<ossf.state.target_tile
                         <<' '<<ossf.state.key_city_tile<<' '<<other.order_march_turns<<' '<<other.order_stalled
                         <<' '<<push_to<<' '<<actor.id<<' '<<actor.tile<<' '<<actor.eta<<' '<<owner
                         <<' '<<(owner>=0 && countries_hostile(board,country,owner))<<' '
                         <<(square.construction?square.construction->type:-1)<<' '<<other.subfront_count
                         <<' '<<ossf.state.own_strength<<' '<<ossf.state.enemy_strength<<' '<<other.land_own_strength
                         <<' '<<ossf.state.best_target_distance<<' '<<ossf.state.attack_target_value
                         <<' '<<ossf.p_siege_capture<<' '<<ossf.p_front_hold<<'\n';""")
    marker="            if (alternatives || eval > best.post_counter_eval) {\n                consider(CounteractionOutcome{\"counter_push\""
    p=change(p,marker,r"""            std::cout<<"Y "<<reaction.post_reaction_eval<<' '<<best.post_counter_eval<<' '<<eval
                     <<' '<<bool(alternatives)<<' '<<nodes_evaluated<<'\n';
"""+marker)
    dest.write_text('#include "echo253.hpp"\n#include "rules/ai_allegiance.hpp"\n'+p,"utf8",newline="\n")


if __name__=="__main__":
    create(*map(Path,sys.argv[1:]))
