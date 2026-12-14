"""Arguments are source path, diagnostic snippet and unused destination."""
from pathlib import Path
import sys
src,check,dst=map(Path,sys.argv[1:])
s=src.read_text(encoding='utf8')
s='#include <iostream>\n#include <stdexcept>\n#include <string>\nint calls52=0,mode52=0;\nstd::string case52;\n'+s
anchor='    const auto& surge = ctx.surge;'
assert s.count(anchor)==1
s=s.replace(anchor,check.read_text(encoding='utf8')+'\n'+anchor)
with dst.open('x',encoding='utf8',newline='\n')as f:f.write(s)
