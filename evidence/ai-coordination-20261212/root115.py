"""Only in scratch. Count work from already prepared facts to the last proposed plan."""
from pathlib import Path
import sys

source, dest = map(Path, sys.argv[1:])
text = source.read_text(encoding="utf8")
for anchor, code in (
    ("return resolve(std::move(trace), canonical_count);", "base_count = canonical_count; return trace;"),
    ("auto add_candidate = [&](JointCandidate&& plan) {",
     "auto add_candidate = [&](JointCandidate&& plan) { ++attempts;"),
    ("validate_candidate_feasibility(board, defs, country, visible, by_id, reach_cache, config, plan);",
     "++checks; validate_candidate_feasibility(board, defs, country, visible, by_id, reach_cache, config, plan);"),
):
    if text.count(anchor) != 1:
        raise ValueError("source drift")
    text = text.replace(anchor, code)
with dest.open("x",encoding="utf8",newline="\n") as f:
    f.write(text)
