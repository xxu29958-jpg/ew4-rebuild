"""Replay a supplied legal subset of seven or eight ordinary proposals for the initial decision."""
from pathlib import Path
import sys
base,repo,out=map(Path,sys.argv[1:4])
sys.path.insert(0,str(base))
from make145 import edit
if not __debug__:
    raise RuntimeError("assertions required")
temp=out/"units"
temp.mkdir()
import subprocess
subprocess.run([sys.executable,"-I","-B","-S",base/"make179.py",base,repo,temp],check=True)
subprocess.run([sys.executable,"-I","-B","-S",base/"context147.py",repo,temp],check=True)
def put(name,text):
    with (temp/name).open("x",encoding='utf8',newline='\n') as f:f.write(text)

s=(temp/"filter179.cpp").read_text(encoding="utf8")
s=edit(s,"#include <iostream>","#include <iostream>\n#include <bit>")
s=edit(s,"if (!trace.surge_admitted || external_index != 12 || kept.size() != (handoff179::side == 11 ? 8u : 7u))",
       """const auto n=static_cast<std::size_t>(std::popcount(handoff179::mask));
        if (!trace.surge_admitted || external_index != 12 || (n!=7 && n!=8)
            || kept.size() != n+static_cast<std::size_t>(handoff179::side == 11))""")
put("filter187.cpp",s)
s=(temp/"observe.cpp").read_text(encoding="utf8")
# Reconstruct the prior policy by removing the single opt-in. Keep the same public interface.
put("prior187.cpp",edit(s,"        limits.finish_started = true;\n",""))
