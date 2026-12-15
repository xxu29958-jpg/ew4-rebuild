"""Bind both different orders to the same policy until the next player."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from settle198 import groups, records, refs, differences, play, responses, previous, sha, dest, assets
assert sha(dest / "window.exe") == sha(previous / "window.exe")
follow = {}
for tag, (j, i, h) in groups.items():
    assert not differences[tag][0]
    first, second = refs[j, i], refs[j, h]
    # A common observation point only. No action depends on this marker.
    rows = [first, (*second[:5], first[5], *second[6:])]
    follow[tag] = play(dest, assets, tag, rows) if assets else responses(dest, tag, rows)
    a, b = follow[tag]
    for packet, slot in zip((a, b), (i, h), strict=True):
        assert packet["I"][0].rng == records[j, slot][0]["F"][0].rng
        assert all(r.seat != first[2] for r in packet["B"])
    if __name__ == "__main__":
        print(tag, len(a["B"]), len(a["A"]), len(b["A"]), a["N"] == b["N"], a["A"] == b["A"],
              a["I"][0][1:5], b["I"][0][1:5], b["E"][0][1:5], a["F"][0].why, b["F"][0].why,
              flush=True)
