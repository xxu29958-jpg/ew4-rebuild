"""Produce the unmodified-runtime observer TU in a fresh scratch directory."""
from pathlib import Path
import hashlib
import sys
src = Path(__file__).resolve().parent
folder = Path(sys.argv[1])
text = (src/"country147.cpp").read_text(encoding="utf8")
edits = [
    (">>ready>>planned>>settled>>", ">>ready>>"),
    ("ensure(sha(encoded())==planned,\"plan hash mismatch\");", "planned=sha(encoded());"),
    ("ensure(sha(encoded())==settled,\"first settlement mismatch\");", "settled=sha(encoded());"),
    ("        snapshot(b,*defs,t.country,true);", "        for (const auto& c : t.candidates) {\n            row(\"Q\", c.id, c.feasible, c.base_score, c.nodes_evaluated, c.root_visits, c.search_horizon,\n                c.total_score, c.id == w.id, c.expected_belief_score, c.worst_belief_score,\n                c.switch_penalty, c.allocator_stage_reached, c.opponent_reply_coverage, c.label);\n        }\n        snapshot(b,*defs,t.country,true);"),
    ("            const int status=int(result.status);", "            auto state_words = random_state(g);\n            std::replace(state_words.begin(), state_words.end(), '\\t', ',');\n            row(\"Z\",digest(state_words));\n            const int status=int(result.status);"),
    ("\nint main(int argc,char** argv)", "\n\nint main(int argc,char** argv)"),
]
for old, new in edits:
    if text.count(old) != 1:
        raise ValueError("observer input changed")
    text = text.replace(old, new)
text = text.rstrip()+"\n"
if hashlib.sha256(text.encode()).hexdigest() != "c06edc44a0eb08112e069d48c7390c7076e75a2e57378b8d8be8f3905ff0d62b":
    raise ValueError("observer mismatch")
with (folder/"orders212.cpp").open("x", encoding="utf8", newline="\n") as stream:
    stream.write(text)
