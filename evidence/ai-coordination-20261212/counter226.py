"""Install a separate all-wait diagnostic in a new directory."""

from pathlib import Path
import sys

here = Path(__file__).resolve().parent
source, dest = map(Path, sys.argv[1:3])
dest.mkdir(parents=True)


def emit(name, text):
    with (dest / name).open("x", encoding="utf8", newline="\n") as out:
        out.write(text)


caption = (here / "handover83.cpp").read_text("utf8")
emit("watch226.inc", caption[: caption.index("int main(")])
emit("counter.cpp", (here / "counter226.cpp").read_text("utf8"))
s = (source / "src/rules/ai_oep_tactics.cpp").read_text("utf8")
marker = "    const OepGenome& best = selected_fixture_seed ? *selected_fixture_seed : pop[0];"
if s.count(marker) != 1:
    raise ValueError("unknown decision path")
s = s.replace(marker, marker + "\n    evidence226::compare(ctx,best,vis);")
p = s.index("namespace ew4::rules {")
emit(
    "compare.cpp",
    s[:p]
    + """namespace evidence226 {
using namespace ew4::rules::oep_detail;
void compare(const ClusterContext&, const OepGenome&, std::span<const std::uint8_t>);
}
"""
    + s[p:],
)
