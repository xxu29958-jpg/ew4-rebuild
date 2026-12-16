"""Extend a measure215 observer without editing the source or observer.
Usage: python observe218.py CLEAN_ROOT MEASURE215_OUTPUT NEW_AUDIT_CPP [NEW_NEGATIVE_DIR]
The last argument creates an intentionally incorrect copy for the admission control.
For that copy, compile observe.cpp with NEW_NEGATIVE_DIR/src first in the include path.
It includes theater_ismcts.cpp directly. Link the normal libraries for this revision.
"""

from pathlib import Path
import sys
import shutil

if not __debug__:
    raise RuntimeError("assertions required")
src, p, audit = map(Path, sys.argv[1:4])
value = (p / "observe.cpp").read_text("utf8")

a = "<<t.after<<'\\n';"
assert value.count(a) == 1
value = value.replace(a, "<<t.after<<'\\t'<<t.reused_steps<<'\\n';")

with audit.open("x", encoding="utf8", newline="\n") as f:
    f.write(value)
if len(sys.argv) == 4:
    raise SystemExit(0)
dest = Path(sys.argv[4]).resolve()
if dest.exists() or any(r.resolve() == dest or r.resolve() in dest.parents for r in (src, p)):
    raise FileExistsError("use a fresh, separate directory")
dest.mkdir()
shutil.copytree(src / "src", dest / "src")
shutil.copyfile(audit, dest / "observe.cpp")

target = dest / "src/search/panel_search.hpp"
value = target.read_text("utf8")
for x, y in [
    ("trace.nodes_evaluated - deferred - ordinary_avoided", "trace.nodes_evaluated - ordinary_avoided"),
    ("1 + probe_deferred + probe_avoided", "1 + probe_avoided"),
    (
        "        const int remaining = admission_left();",
        r"""        const int remaining = admission_left();
        std::cout<<"ROOM\t"<<remaining-deferred<<'\t'<<remaining<<'\t'<<deferred<<'\t'<<stage2_draws<<'\n';""",
    ),
]:
    assert value.count(x) == 1
    value = value.replace(x, y)
target.write_text(value, encoding="utf8", newline="\n")
