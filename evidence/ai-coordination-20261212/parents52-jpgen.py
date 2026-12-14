from pathlib import Path
import sys
q=Path(sys.argv[1])
s=Path('evidence/ai-coordination-20261212/directive44.cpp').read_text(encoding='utf8')
s='#include "rules/card_action.hpp"\n'+s
m='        if (tick==first_cut || tick==last_cut) {'
assert s.count(m)==1
s=s.replace(m,(q/'parents52-jp.inc').read_text(encoding='utf8')+'\n        if (tick==first_cut || tick==1115 || tick==1117 || tick==last_cut) {')
with (q/'japan.cpp').open('x',encoding='utf8',newline='\n')as f:f.write(s)
