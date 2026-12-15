"""Build an alternating-order measurement unit from this revision only."""
from pathlib import Path
import sys
from make145 import edit

repo, dest = map(Path,sys.argv[1:])
code=(repo/"src/rules/theater_ismcts.cpp").read_text(encoding="utf8")
code=edit(code,"return fixed_draws &&", "return enabled170 && fixed_draws &&")
code=edit(code,"    ew4::search::run(model, limits, canonical_count, trace);",
          (Path(__file__).parent/"bench170.inc").read_text(encoding="utf8").rstrip())
with dest.open("x",encoding="utf8",newline="\n") as f:
    f.write('#include "probe149.hpp"\n#include "rules/theater_joint_tree.hpp"\n#include <chrono>\n')
    f.write('static bool enabled170 = false;\n'+code)
