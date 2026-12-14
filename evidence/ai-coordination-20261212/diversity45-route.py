"""Create an observer of the 1805 challenge between two player prompts."""
import sys
from pathlib import Path

src = Path(sys.argv[1])
dst = Path(sys.argv[2])
data = src.read_text(encoding='utf8')
def replace(old, new):
    global data
    if data.count(old) != 1:
        raise ValueError(old)
    data = data.replace(old, new)

replace('// One handover from an already running world. Never issue a player command.',
        '// Inspect the AI handover after ending an already played player turn on a copy.')
replace('#include "rules/country_turn.hpp"', '#include "rules/country_turn.hpp"\n#include "rules/battle_turn.hpp"')
replace('    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.battle.player_won &&',
        '''    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.battle.player_won &&
            !g.ai.followup && g.turn.current_country==2 && !computer_turn(b,g.turn.current_country),
            "Expected the player's saved position");
    advance_battle_turn(g.position,defs,g.battle,g.turn,g.battle_random,&g.strategy_random);
    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.battle.player_won &&''')
replace('if (g.battle.round!=round || g.turn.prompt==TurnPrompt::round_notice)',
        'if (g.turn.prompt==TurnPrompt::round_notice)')
replace('require(++tick<=6000,', 'require(g.battle.round<=round+1 && ++tick<=6000,')
with dst.open('x', encoding='utf8', newline='\n') as stream:
    stream.write(data)
