"""Create an isolated single-factor control. Link this object in front
of the 06f202a rules library only in the no-U first-country observer.
OEP and all other consumers still receive the active configuration.
"""

from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
a = (src / "src/rules/theater_joint_tree.cpp").read_text("utf8")
old = "    if (defs.ai_ablation.operator_trial.surge(country)) {"
if a.count(old) != 1:
    raise ValueError("unexpected joint source")
with (out / "control221.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(a.replace(old, "    if (false) {"))
