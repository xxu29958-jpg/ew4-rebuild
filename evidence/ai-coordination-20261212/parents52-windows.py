"""Prepare two observations from parts made with parents52-tally14.py.
Old and new sources are both built in the new tree. Include the stock
directive44.cpp from this evidence directory. No change in tick handling.
"""
from pathlib import Path
import sys
e,q=map(Path,sys.argv[1:])
def put(f,t):
 with (q/f).open('x',encoding='utf8',newline='\n') as w:w.write(t)
def swap(s,x,y):
 assert s.count(x)==1,x
 return s.replace(x,y)
t=(e/'directive44.cpp').read_text(encoding='utf8')
t=swap(t,'    const int first=argc', '    operator_counter=trace52;\n    const int first=argc')
t=swap(t,'            decision_observer=&w;', '            tick52=tick;\n            decision_observer=&w;')
put('window.cpp',(q/'parents52-header.inc').read_text(encoding='utf8')+'\n'+t)
for name,file in [('old52','prev-probe'),('revised52','rank14-tactics')]:
 t=(q/(file+'.cpp')).read_text(encoding='utf8')
 t=swap(t,'std::optional<AiPlan> plan_oep_tactical_action(',f'std::optional<AiPlan> {name}(')
 if name=='revised52':
  t=swap(t,'int mode52=0;\nstd::string case52;\nint calls52=0;','extern int mode52, calls52;\nextern std::string case52;')
 put(name+'.cpp',t)
