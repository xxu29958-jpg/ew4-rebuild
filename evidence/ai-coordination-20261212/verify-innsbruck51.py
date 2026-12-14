"""Offline checks for four independent Bavarian decisions. No client or private inputs."""
from pathlib import Path
import csv
from collections import defaultdict

if not __debug__:
    raise SystemExit("Run without -O")
BASE = Path(__file__).resolve().parent


def table(name):
    with (BASE / (name + ".tsv")).open(encoding="utf-8-sig") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def one(rows):
    r, = rows
    return r


def rows(name):
    return table("innsbruck51-" + name)


choices = {r["cut"]: r for r in rows("choices")}
turns = {r["cut"]: r for r in rows("steps")}
stages = rows("stages")
authority = rows("authority")
ui = {(r["version"], r["tile"]): r for r in rows("ui")}
assert set(choices) == set(turns) == {"old-256", "old-258", "new-245", "new-246"}
assert len(stages) == 398 and len(ui) == 10 and len(authority) == 17
assert choices["old-256"]["portfolio"] == choices["new-245"]["portfolio"]
assert len({r["cut_sha256"] for r in choices.values()}) == 4
settled = {(r["tag"], r["tick"]): r for r in table("draw50-actions")}
assert settled["old2", "257"]["cities"] == settled["new2", "542"]["cities"] == "1"
assert settled["old2", "257"]["unit"] == "100" and settled["new2", "542"]["unit"] == "5"
assert settled["old2", "261"]["other_loss"] == "22"
assert settled["new2", "540"]["other_loss"] == "55"
for v, owner, who in [("old", "14", "迪罗伊"), ("new", "0", "内伊")]:
    assert ui[v, "7448"]["country"] == owner and who in ui[v, "7448"]["description"]
    assert ui[v, "7017"]["country"] == ui[v, "6797"]["country"] == "14"
    assert ("迪罗伊" in ui[v, "7017"]["description"]) == (v == "new")

for cut, choice in choices.items():
    turn = turns[cut]
    old, tick = cut.split("-")
    first = choice["unit"] == "100"
    assert turn["tick"] == tick and turn["seat"] == choice["seat"] == "14"
    assert turn["target"] == choice["front"] == "7448" and turn["assigned"] == "1"
    assert turn["dst"] == choice["step"] and turn["unit"] == choice["unit"]
    assert turn["oep"] == choice["outcome"] and turn["legal"] == choice["possible"]
    assert turn["oep"] == ("oep_accepted" if old == "old" else "oep_explicit_wait")
    assert int(choice["prefix"]) == (258 if old == "old" else 246)
    assert choice["trial_move"] == "1"
    assert ("7448,-1,0,0" if first else "7019,6804,0,0") in choice["portfolio"].split("|")
    if not first:
        assert choice["trial_available"] == choice["trial_attack"] == "1"
        assert choice["trial_enemy"] == "28" and choice["trial_self_loss"] == "0"
        assert choice["trial_other_loss"] == ("22" if old == "old" else "23")

    t = [r for r in stages if r["cut"] == cut]
    assert len({r["seed"] for r in t}) == 1
    assert len([r for r in t if r["stage"] == "pool"]) == 84
    winner = one(r for r in t if r["stage"] == "selected")
    check = one(r for r in t if r["stage"] == "reprice")
    for k in "sequence sig orders rank ply1 ply2 ply3 total has2 has3".split():
        assert winner[k] == check[k]
    considered = [r for r in t if r["stage"] in ("greedy", "middle", "final", "deferred")]
    assert int(winner["rank"]) == max(int(r["rank"]) for r in considered)
    assert winner["total"] == choice["total"]
    same = defaultdict(list)
    for r in t:
        if r["stage"] == "pool" and r["pass"] == "3":
            same[r["sequence"]].append(r)
    mixed = [rr for rr in same.values() if len({r["rank"] for r in rr}) > 1]
    assert len(mixed) == {"old-258": 1, "new-245": 2}.get(cut, 0)
    cover = [r for r in t if r["stage"] == "cover"]
    chain = [r for r in authority if r["cut"] == cut and r["event"] == "applied"]
    if cut == "new-246":
        assert not cover and not chain
        continue
    assert [r["id_or_site"] for r in chain] == (["100", "101", "182"] if first else ["101", "182"])
    assert len(cover) == 2 and all(int(r["rank"]) > int(winner["rank"]) for r in cover[:1])
    assert all("7018/7017/90/90/0" in r["ours_after_reply"].split(",") for r in cover)
    if cut == "old-256":
        assert winner["sig"] == cover[1]["sig"] and winner["rank"] == cover[1]["rank"]
    elif cut == "new-245":
        assert all({r["total"] for r in rr} == {"-18", "-968"} for rr in mixed)
        assert [r["total"] for r in cover] == ["-386", "-423"]
        assert winner["total"] == "-626"
        assert one(r for r in t if r["stage"] == "deferred")["orders"] == winner["orders"] == "-"
        assert all(r["orders"] not in {w["orders"] for w in cover} for r in t if r["stage"] == "pool")
        alone = [r for r in t if r["stage"] == "isolated"]
        assert [r["total"] for r in alone] == ["-626", "-689", "-968", "-809"]
        assert "7018/7018/90/90/69" in alone[0]["ours_after_reply"]
        assert "7018/7018/90/90/8" in alone[1]["ours_after_reply"]
        assert chain[0]["owner_before_or_threat"] == "2" and chain[0]["owner_after_or_fire"] == "14"
        assert {r["stage"] for r in t if r["orders"] == alone[2]["orders"]} >= {"middle", "final"}
print("OK: 4 private cuts, 398 observations, old and new R3 owners, conditional cover and mixed feedback.")
