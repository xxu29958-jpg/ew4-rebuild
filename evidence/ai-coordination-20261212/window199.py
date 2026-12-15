"""Follow the actual paired orders until control returns to the player."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run199 import (assets, cut, dest, folder, label, local, sha)
from window164 import play
from results152 import responses

leader = local[11]["U"][0]
rows = []
for s, a in local.items():
    start = a["I"][0]
    end = a["F"][0]
    path = folder / (end.digest + ".ew4save")
    assert sha(path) == end.digest
    rows.append((label, s, start.seat, start.round, leader[-2], leader[5], end.digest, path))
both = play(dest, assets, cut, rows) if assets else responses(dest, cut, rows)
for s, side in zip(local, both, strict=True):
    assert side["I"][0].rng == local[s]["F"][0].rng
    assert all(r.seat != rows[0][2] for r in side["B"])
    if __name__ == "__main__":
        print(s, side["I"][0][1:5], side["E"][0][1:5], side["F"][0][1:-1])
        for r in side["A"]:
            if r.owner == 1 or r.uid in leader[7:10] or r.opponent in leader[7:10] or 5057 in (r.src, r.dst):
                print(s, *r[:16])
