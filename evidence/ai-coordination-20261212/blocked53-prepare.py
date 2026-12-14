# Build both observations under the same driver and state.
from pathlib import Path
import sys
import subprocess
e=Path(__file__).resolve().parent
q=Path(sys.argv[1])
q.mkdir()
def put(file,body):
 with (q/file).open('x',encoding='utf8',newline='\n')as w:w.write(body)
def rep(t,x,y):
 assert t.count(x)==1,x
 return t.replace(x,y)
def read(f):return (q/f).read_text(encoding='utf8')
# Invoke from the repository root on cc2f141. Use the two prior files
# verbatim. Produce only diagnostic sources in a fresh output directory.
for file in ('ai_oep_tactics.cpp','ai_oep_internal.hpp'):
 prior='adb40f56ce89f41f74e8914dfce89c490b7f5edd:src/rules/'+file
 put('old-'+file,subprocess.check_output(['git','show',prior]).decode('utf8'))
for gen,dest,src in [('baseline','blocked.cpp',q/'old-ai_oep_tactics.cpp'),('current','current.cpp',Path('src/rules/ai_oep_tactics.cpp'))]:
 subprocess.run([sys.executable,'-I','-B',e/('blocked53-'+gen+'.py'),q/dest,src],check=True)
t=(e/'directive44.cpp').read_text(encoding='utf8')
t=rep(t,'    const int first=argc', '    operator_counter=trace52;\n    const int first=argc')
t=rep(t,'            decision_observer=&w;', '            tick52=tick;\n            decision_observer=&w;')
put('window.cpp',(e/'parents52-header.inc').read_text(encoding='utf8')+'\n'+t)
t=read('blocked.cpp')
t=rep(t,'std::optional<AiPlan> plan_oep_tactical_action(','std::optional<AiPlan> old52(')
loc=Path('src/rules/ai_oep_search.cpp').read_text(encoding='utf8')
t+='\n'+loc[loc.index('namespace ew4::rules::oep_detail {'):loc.index('void repair_genome_choreography(')]+'}\n'
t=rep(t,'"rules/ai_oep_internal.hpp"','"old-ai_oep_internal.hpp"')
t=''.join('#define '+v+' prior53_'+v+'\n' for v in 'OepEvaluationCache OepIdentity OepFinalistCount OepParent evaluation_key refill_oep_finalists rank_oep_parents'.split())+t
put('old53.cpp',t)
t=rep(read('current.cpp'),'std::optional<AiPlan> plan_oep_tactical_action(','std::optional<AiPlan> revised52(')
t=rep(t,'int mode52=0,calls52=0;\nstd::string case52;','extern int mode52,calls52;\nextern std::string case52;')
put('new53.cpp',t)
