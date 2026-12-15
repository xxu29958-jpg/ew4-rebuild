"""Specialize the existing offline verifier for a 96-node tree decision."""
import sys
from pathlib import Path
report, repo, out = map(Path, sys.argv[1:])
sys.path.insert(0, str(report))
from arms152 import create
create(repo, report, out)
source = (out / "read152.cpp").read_text(encoding="utf-8")
pattern = "!limits.staged || limits.max_node_budget != 96"
assert source.count(pattern) == 1
tree = "limits.staged || !limits.use_tree || limits.single_ply || !limits.stable_roots || limits.max_node_budget != 96"
with (out / "read198.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(source.replace(pattern, tree))
