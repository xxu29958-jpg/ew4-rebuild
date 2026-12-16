"""Use the existing external portfolio gate exactly once, and log all actual commands."""

import sys
import subprocess
from pathlib import Path

if not __debug__:
    raise RuntimeError("checks required")
here = Path(__file__).resolve().parent
repo, dest = map(Path, sys.argv[1:3])
for name, args in [("make199.py", [here, repo, dest]), ("orders218.py", [dest])]:
    subprocess.run([sys.executable, "-B", "-I", "-S", here / name, *args], check=True)
prev = (dest / "country199.cpp").read_text("utf8")
preamble = prev[: prev.index("// Offline only.")]
if not ("namespace handoff179" in preamble and len(preamble) < 512):
    raise ValueError("preamble")
code = (dest / "orders218.cpp").read_text("utf8")
extra = prev[
    prev.index("        for (const auto& c : t.candidates) {\n            if (!c.surge)") : prev.index(
        "        snapshot(b,*defs,t.country,true);"
    )
]
for old, new in [
    ("key>>hash>>ready>>std::ws", "key>>hash>>ready>>handoff179::mask>>handoff179::side>>std::ws"),
    ("&& std::getline(std::cin,path)){", "&& std::getline(std::cin,path)){\n        handoff179::ready=true;"),
    ("planned=sha(encoded());", 'ensure(!handoff179::ready,"portfolio bypassed"); planned=sha(encoded());'),
    ("        snapshot(b,*defs,t.country,true);", extra + "        snapshot(b,*defs,t.country,true);"),
]:
    if code.count(old) != 1:
        raise ValueError(old)
    code = code.replace(old, new)
with (dest / "orders225.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(preamble + code)
