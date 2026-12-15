from pathlib import Path
import sys
source = Path("src/rules/theater_ismcts.cpp").read_text(encoding="utf-8")
here = Path(sys.argv[1])
needle = "    ew4::search::run(model, limits, canonical_count, trace);"
assert source.count(needle)==1
probe = here/"order163.inc"
out = Path(sys.argv[2])
out.open("x",encoding="utf8",newline="\n").write('#include "probe149.hpp"\n' + source.replace(needle,probe.read_text(encoding="utf8")))
