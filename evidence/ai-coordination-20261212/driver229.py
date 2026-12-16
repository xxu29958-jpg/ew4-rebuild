"""Prepare the old resolver as an oracle, and observe the new adapter.
Both source trees must be pristine. Write only to an empty scratch location.
"""

from pathlib import Path
import sys

old, new, dest = map(Path, sys.argv[1:])
f = (old / "src/rules/field_supply.cpp").read_text("utf8")
old_settlement = (
    f[: f.index("// Search backwards")]
    + "}\n"
    + f[f.index("void settle_theater_support(") : f.index("void settle_field_supply(")].replace(
        "void settle_theater_support(", "void previous_support("
    )
    + "}\n"
)
(dest / "settle229.cpp").open("x", encoding="utf8", newline="\n").write(old_settlement)
g = (new / "src/rules/theater_joint_intel.cpp").read_text("utf8")
mark = "                if (rows.front().cost >= 0) continue;"
assert g.count(mark) == 1
g = '#include "control229.hpp"\n' + g.replace(
    mark, "                probe229::judge(board, defs, country, visible, s, iso_tile, rows);\n" + mark
)
(dest / "watch229.cpp").open("x", encoding="utf8", newline="\n").write(g)
base = Path(__file__).with_name("observe229.cpp").read_text("utf8")
now = base.replace(
    '#include "rules/field_supply.hpp"', '#include "rules/field_supply.hpp"\n#include "control229.hpp"'
).replace(
    "        int count=0;",
    "        auto shadow = board;\n        probe229::settle(shadow,defs,country);\n        int count=0;",
)
assert "probe229::settle" in now
(dest / "now229.cpp").open("x", encoding="utf8", newline="\n").write(now)
