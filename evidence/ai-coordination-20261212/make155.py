from pathlib import Path
import sys
repo, out = map(Path,sys.argv[1:3])
here = Path(__file__).resolve().parent
src = (repo / 'src/rules/theater_ismcts.cpp').read_text(encoding='utf-8')
line = "    ew4::search::run(model, limits, canonical_count, trace);"
if src.count(line) != 1:
    raise RuntimeError("unexpected entry")
with (out / 'look155.cpp').open("x",encoding="utf-8",newline="\n") as f:
    f.write('#include "probe149.hpp"\n#include "rules/theater_joint_tree.hpp"\n')
    f.write(src.replace(line,(here / 'snapshot155.inc').read_text(encoding='utf-8').rstrip()))
