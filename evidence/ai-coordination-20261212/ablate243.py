"""Single-mechanism interventions for the current decision only, at a fixed review."""
from pathlib import Path
import sys

src, directory = map(Path, sys.argv[1:])
body = (src/"src/rules/ai_garrison.cpp").read_text(encoding="utf8")
directory.mkdir(exist_ok=True)
changes = [
    ("claims", "if (immediate && !available_to_cover", "if (immediate && omit() && !available_to_cover"),
    ("trigger", "needs_vacancy = holder &&", "needs_vacancy = omit() && holder &&"),
    ("destination", "if (immediate && city.unit) query.", "if (omit() && immediate && city.unit) query."),
    ("destination", "if (immediate) {", "if (omit() && immediate) {"),
]
for omit in ("claims","trigger","destination"):
    t = body
    for name,from_,to in changes:
        if name == omit:
            if t.count(from_) != 1:
                raise ValueError(from_)
            t = t.replace(from_,to)
    with (directory/(omit+".cpp")).open("x",encoding="utf8",newline="\n") as f:
        f.write("static bool omit(){return false;}\n"+t)
