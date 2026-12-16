"""Check the public receipts and recompute all of the paired totals."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("assertions required")
blob = Path(__file__).with_name("liquidity236.json").read_text(encoding="utf8").encode("utf8")
assert sha256(blob).hexdigest() == "0bc1ded7a1329896ca9925f8a7714a9a208147e3b9f199856f1f7b338bc81ef3"
data = json.loads(blob)
assert list(map(sum, zip(*data["scan"]))) == [623, 1, 3066, 3, 120]
claims = data["receipts"]
assert len(claims) == len(set(tuple(t[:2]) for t in claims)) == 99
for t in claims:
    site, card, sector, gold, steel, extra, need, runway, ok, price, n, headroom, first, offer, count, paid, goods, work, old = t
    assert need == 322 + extra - 138 and 835 // need == runway == 4 and ok and headroom
    assert first == 13472 and offer == 2 and price == paid == 88 and count == n == 4
    assert goods == 200 >= need and gold + paid <= 9999 and work >= 0
assert sum(t[-1] for t in claims) == 95
assert any(t[:6] == [8249, 0, 3, 60, 0, 4] for t in claims)
q = data["escrow"]["integer"]
assert q["cases"] == q["any_no"] + q["any_ok"] == q["limited_no"] + q["limited_ok"] == 4096
assert q["proof_no"] + q["loose_infeasible"] == q["limited_no"]
assert q["work96_no"] + q["work96_ok"] + q["interrupted"] == 4096 and q["work96_max_work"] <= 96
p = data["escrow"]["transfer"]
assert p["complete_proved"] == p["cases"] == 512 and p["small_max"] <= 96
assert p["small_proved"] + p["unresolved_with_route"] == 512 and p["complete_witness"] == p["known_good"]
d = data["relay"]
assert d["sessions"] * 16 == d["decisions"] and d["decisions"] * 216 == d["priced"]
assert d["targets"] == d["decisions"] * 5 == d["absent"] + d["exact"] + d["underpriced"]
assert d["absent"] == d["proved"] + d["skipped"] and d["nodes"] <= 96 * d["calls"]
assert d["calls"] > d["decisions"] and d["paired"] <= d["sessions"]
for who in ("self", "peer"):
    assert sum(d[who + "_" + k] for k in ("plus", "zero", "minus")) == d["paired"]

starts = data["starts"]
assert len(starts) == 11 and len(set(t["cluster"] for t in starts)) == 4
assert Counter(s["seat"] for s in starts) == {0: 6, 1: 3, 2: 2}
for s in starts:
    assert len({t["opening"] for t in s["models"].values()}) == 1
    assert len({t["turn"] for t in s["models"].values()}) == 1
    assert set(s["models"]) == {"base", "admit", "buy", "full"}
    for arm, m in s["models"].items():
        assert [p["name"] for p in m["powers"]] == ["fra", "gbr"]
        assert m["work"]["peak"] == 96 and m["work"]["nodes"] <= 96 * m["work"]["reviews"]
        assert 0 <= m["total"]["served"] <= m["total"]["hires"]
        assert 0 <= m["duels"] <= m["skirmishes"] <= m["commands"]
        if arm == "base":
            assert not m["fork"]
        else:
            index, left, right = m["fork"]
            assert index >= 0 and left != right
            if arm == "admit":
                assert right[2] in ("4", "card")
            if arm == "buy":
                assert right[2] in ("13", "trade")
for tag, total in data["totals"].items():
    items = [s["models"][tag] for s in starts]
    for section in ("work", "total"):
        for name, value in total[section].items():
            fn = max if name in ("peak", "peak_bytes") else sum
            assert value == fn(t[section][name] for t in items)
    for j in (0, 1):
        for name, value in total["powers"][j].items():
            assert value == sum(t["powers"][j][name] for t in items)
        assert total["loss"][j] == sum(t["loss"][j] for t in items)
    assert total["duels"] == sum(t["duels"] for t in items)
    assert total["interactions"] == sum(t["skirmishes"] for t in items)
    print(tag, "mobile purchases", total["total"]["hires"], "direct engagements", total["duels"])
print("236 OK")
