"""Read an already paid ordinary proposal on the original decision context."""
from pathlib import Path
from sys import argv, path
base,repo,out=map(Path,argv[1:])
path.insert(0,str(base))
from arms152 import create

if not __debug__:
    raise RuntimeError("enable assertions")

create(repo,base,out)
s=(out/"read152.cpp").read_text(encoding="utf8")
old='if (!limits.staged || limits.max_node_budget != 96)'
assert s.count(old)==1
s=s.replace(old,'if (limits.staged || !limits.use_tree || limits.max_node_budget != 96)')
with (out/"read189.cpp").open('x',encoding="utf8",newline="\n") as f: f.write(s)
