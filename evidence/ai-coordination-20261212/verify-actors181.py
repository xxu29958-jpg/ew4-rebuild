"""Audit the redacted transfer ledger, independently of the two native builds."""
from hashlib import sha256
from pathlib import Path
import json
import re

if not __debug__:
    raise RuntimeError("assertions required")
raw = Path(__file__).with_name("actors181.json").read_bytes()
# The original local receipt ended in CRLF. Pin the exact committed LF
# bytes, tolerating only this single, final checkout difference.
canonical = raw[:-2] + b"\n" if raw.endswith(b"\r\n") else raw
assert sha256(canonical).hexdigest() == "f205cf8fa1d7035ad952d8f7c19b473180a31e6e25a72d4d351f6a9dac9d7759"
evidence = json.loads(raw)
cases, changed = {}, set()
for key, exposed, size, events, cost, choice, difference, digest in evidence["arms"]:
    assert all(re.fullmatch("[0-9a-f]{64}", token) for token in (key, digest))
    assert key not in cases and exposed in (0, 1) and difference in (0, 1)
    assert 0 <= choice < size and events >= size and 0 < cost <= 96
    cases[key] = exposed, size, events, cost, choice, difference
    if difference:
        changed.add(key)
assert len(cases) == 143 and sum(r[0] for r in cases.values()) == 130
for j, field in enumerate(("candidates", "events", "paid"), 1):
    assert sum(r[j] for r in cases.values()) == evidence["totals"][field]
affected = set()
replaced = won = 0
for key, slot, source, destination, score, assigned, origin, gone, options, found, tile in evidence["changes"]:
    exposed, n, _, _, selected, diff = cases[key]
    assert exposed and diff and 0 <= slot < n and (key, slot) not in affected
    affected.add((key, slot))
    assert source != destination and assigned > 0 and origin >= 0
    assert assigned in gone and len(set(gone)) == len(gone)
    assert len({u for u, _, _ in options}) == len(options)
    assert all(u not in gone and t >= 0 and strength > 0 for u, t, strength in options)
    first = max(options, key=lambda r: r[2], default=(0, -1, 0))
    assert (found, tile) == tuple(first[:2])
    replaced += bool(found)
    if slot == selected:
        won += 1
        assert [source, destination, assigned, origin, score, found, tile] == [6, 0, 134, 5076, 52, 0, -1]
assert changed == {k for k, i in affected}
assert (len(changed), len(affected), replaced, won) == (9, 15, 12, 1)
assert evidence["normal"]["off"] == [11, 1055] and evidence["normal"]["normal"] == len(cases)
print("Matched transfers, surviving leaders and unavailable slots checked")
