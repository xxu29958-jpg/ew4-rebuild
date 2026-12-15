"""Separately examine the available amount and the publication of unchanged tree options."""
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[1])
from make145 import edit
repo,out=map(Path,sys.argv[2:])
src=(repo/"src/rules/theater_forward_model.cpp").read_text(encoding="utf8")
for mode,version in {
        "amount": edit(src,"            if (active && !funded) return;",""),
        "option": edit(src,"(active ? 0 : sec->uncommitted_reserve_strength);",
                        "sec->uncommitted_reserve_strength;"),
        "both": None
}.items():
    folder=out/mode/"build"
    folder.mkdir(parents=True)
    if version:
        with (folder/"side.cpp").open("x",encoding="utf8",newline="\n") as f:
            f.write(version)
