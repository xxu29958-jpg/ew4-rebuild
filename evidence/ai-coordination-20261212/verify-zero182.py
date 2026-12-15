"""Check the small disclosure without a game binary, saves, or private paths."""
import hashlib
import json
import re
from pathlib import Path

if not __debug__:
    raise SystemExit("Run without -O")
data = Path(__file__).with_name("zero182.json").read_bytes()
assert hashlib.sha256(data).hexdigest() == "82f64227f249b591bcf8266a001bd50f1d31a07cbc26b5a510ef1da2647b666a"
report = json.loads(data)
records = report["records"]
assert len(records) == 329 and report["off"] == 11
by_input = {}
for key, earlier, n, events, cost, choice, changed in records:
    assert re.fullmatch("[0-9a-f]{64}", key) and key not in by_input
    assert earlier in (0, 1) and 0 <= choice < n and events > 0 and 0 < cost <= 96
    assert sorted(set(changed)) == changed and all(0 <= i < n for i in changed)
    by_input[key] = choice, changed
for arm, expected in [(1, (67, 755, 1990, 5477, 39, 140, 17)), (0, (262, 1827, 9100, 23073, 1, 4, 1))]:
    part = [r for r in records if r[1] == arm]
    assert (len(part), *(sum(r[i] for r in part) for i in range(2, 5)),
            sum(bool(r[6]) for r in part), sum(len(r[6]) for r in part),
            sum(r[5] in r[6] for r in part)) == expected
totals = report["totals"]
for i, label in enumerate(["slots", "events", "nodes"], 2):
    assert totals[label] == sum(r[i] for r in records)
assert totals["Y"] == totals["H"] == 4339 and totals["no_holders"] == 452
assert totals["B"] == totals["slots"] and (totals["R"], totals["C"]) == (286, 285)
views = report["consumers"]
seen = set()
for key, control, turn, seat, slot, old, new, local in views:
    assert key not in seen and turn > 0 and seat >= 0
    seen.add(key)
    choice, changed = by_input[key]
    assert choice == slot and control == int(slot not in changed)
    assert old >= new >= 0 and old - new == 1 - control
    if not control:
        (hold,) = local
        action, actor, goal, eta, path = hold
        assert action == "hold_line" and int(actor) > 0 and int(goal) >= 0 and int(eta) > 0 and path
    else:
        assert not changed
assert len(seen) == 26 and all(k in seen for k, (i, d) in by_input.items() if i in d)
print("329 inputs, 144 bindings, 18 selected corrections, 8 unchanged consumers")
