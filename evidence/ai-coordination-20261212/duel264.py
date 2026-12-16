"""Instrument the existing full game only for paired diagnostics."""
from pathlib import Path
import sys
root,d,prior=map(Path,sys.argv[1:4])
sys.path.insert(0,str(prior))
from pulse254 import change
import readback254
d.mkdir()
readback254.create(root,d/'log')
s=(root/'tools/playthrough.cpp').read_text('utf8')
s=change(s,'        if (mode == "resume-world") {','''        if (mode == "resume-world") {
            readback254::live=true;
            decision_observer=&readback254::observer;''')
s=change(s,'        ++steps;\n        if (trace) trace->step',
          '        ++steps;\n        audit253::tick=steps;\n        if (trace) trace->step')
s=change(s,'            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,advisor_seed,',
         '            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,campaign_seed.value_or(advisor_seed),')
with (d/'live.cpp').open('x',encoding='utf8',newline='\n')as out:
    out.write('#include "readback254.hpp"\n'+s)
