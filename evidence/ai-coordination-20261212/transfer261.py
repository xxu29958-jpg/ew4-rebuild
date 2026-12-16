"""Offline direct-site pulse, with acting-seat rosters at actual transfers of control."""
from pathlib import Path
import subprocess
import sys

a,d=map(Path,sys.argv[1:3])
here=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit
d.mkdir()
subprocess.run([sys.executable,'-B','-I','-S','-X','utf8',here/'track259.py',a,d/'old',here],check=True)
def emit(name,t):
    with (d/name).open("x",encoding='utf8',newline='\n')as f:f.write(t)


t=(a/'src/rules/theater_forward_state.cpp').read_text('utf8')
t=edit(t,'                dst->relief_strength = sat_add_int(dst->relief_strength, credit);',
'''                if(observationMask259 && active && site>=0 && site!=dir.target) credit=0;
                dst->relief_strength = sat_add_int(dst->relief_strength, credit);''')
emit('forward.cpp','extern bool observationMask259;\n'+t)
t=(d/'old/duel.cpp').read_text('utf8')
t=edit(t,'    int steps = starting_step, round_start_step = steps, observed_round = game.battle.round;',
r'''    const int subject261=game.turn.current_country;
    int last261=-1;
    int steps = starting_step, round_start_step = steps, observed_round = game.battle.round;''')
t=edit(t,'        if (record) record->country_boundary(game.battle.round,game.turn.current_country,steps);',
r'''        if(game.turn.current_country!=last261) {
            if(game.turn.current_country==subject261 || last261==subject261) {
                std::cout<<"H "<<steps+1<<' '<<game.battle.round<<' '<<last261<<' '<<game.turn.current_country<<'\n';
                for(auto tile:formation_tiles(game.position,subject261)) {
                    const auto& member=*game.position.tiles[tile].unit;
                    std::cout<<"I "<<member.identity<<' '<<tile<<' '<<member.strength<<' '
                         <<member.command_sector<<' '<<member.turns_isolated<<'\n';
                }
            }
            last261=game.turn.current_country;
        }
        if (record) record->country_boundary(game.battle.round,game.turn.current_country,steps);''')
t=edit(t,'                const auto& pending = *game.ai.submitted;',
r'''                const auto& pending = *game.ai.submitted;
                if(acting_country==subject261)
                    std::cout<<"U "<<steps<<' '<<actor_round<<' '
                             <<tools::JointExecutionRecord::submitted_actor(game.position,game.ai)<<' '
                             <<int(pending.kind)<<' '<<pending.source<<' '<<pending.target<<'\n';''')
emit('duel.cpp',t)
