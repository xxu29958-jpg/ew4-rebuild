"""Combine the two scratch headers emitted by root115.py for an interleaved measurement."""
from pathlib import Path
import subprocess
import sys

p = Path(sys.argv[1])
a, b = [(p / n / "observe115.hpp").read_text(encoding="utf8") for n in ("before", "admission")]
start = "JointDecisionTrace PreparedDecision::generate()"
old = a[a.index(start):a.index("JointDecisionTrace PreparedDecision::supplied")]
old = old.replace(start, start.replace("generate", "previous"))
lookup = subprocess.check_output(["git", "show", "d2edcb8:src/search/assignment.hpp"]).decode()
lazy = lookup[lookup.index("template<class Candidate"):lookup.index("struct ProbeLimits")]
lazy = lazy.replace("bool insert_unique(", "bool insert_baseline(")
old = old.replace("insert_unique_root_candidate(candidates, root_plans, std::move(plan))",
                  "insert_baseline(candidates, root_plans, std::move(plan), theater_joint_detail::commitment_signature)")
decl = "JointDecisionTrace generate();"
b = b.replace(decl, decl + "\n    JointDecisionTrace previous();")
b = b.replace(start, lazy + old + start)
with (p / "paired/observe115.hpp").open("x",encoding="utf8",newline="\n") as f:
    f.write(b)
