"""Reduce existing local captures to numeric, path-free paired receipts.
Arguments: inputs214 probe215 cases218 omitted221 pilot222 actual223 destination.
All saves and routing data stay with the private holder.
"""

from pathlib import Path
import json
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from capture215 import normalized, part


def read(fp):
    data = {}
    for line in fp.read_text("utf8").splitlines():
        typ, _, content = line.partition("\t")
        if typ == "BEG":
            k = content.strip()
            assert k not in data
            data[k] = []
        else:
            data[k].append(line)
    return data


def fetch(tag):
    name = "roots" if tag == "omit" else tag
    lines = iter((q / (name + ".txt")).read_text("utf8").splitlines())
    tasks = {}
    for header in lines:
        i, h, info, n, file = header.split(maxsplit=4)
        tasks[i] = "\n".join(
            [header, *([next(lines) for _ in range(int(n))] if name == "historical" else []), ""]
        )
    prior = json.loads((q / (name + ".json")).read_bytes())
    assert set(prior) == set(tasks)
    for f in (prev / f"verified-{name}-focus.raw", current / f"{name}.raw"):
        replace = read(f)
        assert replace.keys() <= prior.keys()
        prior.update(replace)
    if tag == "omit":
        prior = read(without)
    assert set(prior) == set(tasks)
    return prior, tasks


def ends(rows):
    t = part(rows, "T")[0]
    if t[5] != "staged_shared_panel_ply4":
        return "other"
    p = part(rows, "P")
    if not p[-1][-1] == "1":
        return "aborted"
    if int(t[10]) == 64:
        return "horizon"
    g = len([v for v in part(rows, "E") if v[:1] == ["4"] and v[2] == "0" and int(v[9]) < 0])
    assert g > 0
    if 96 - int(t[6]) < g + 1:
        return "empty"
    return "possible"


def numbers(v, key):
    return [list(map(int, row)) for row in part(v, key)]


def fields(v):
    digits = normalized(v, False)
    return [digits["candidates"], digits["draws"], numbers(v, "E"), digits["panels"]]


def export():
    ids = {}
    for tag in ("play", "historical", "roots", "omit"):
        old, _ = fetch(tag)
        attempt = read(pilot / (tag + "-1.raw"))
        cur = read(out / (tag + "-1.raw"))
        assert cur.keys() <= attempt.keys() <= old.keys()
        for k, base in old.items():
            x = fields(base)
            cheap = attempt.get(k, base)
            tries = numbers(cheap, "TRY")
            assert not tries or k in cur
            target = cur.get(k, base)
            identity = part(base, "T")[0]
            assert all(part(o, "T")[0][:6] == identity[:6] for o in (cheap, target))
            reason = "attempt" if tries else ends(base)
            if reason == "possible":
                assert x[1] == 2 and k in attempt
                reason = "constant_control"
            if not tries:
                assert x == fields(cheap) == fields(target)

            def extra(v):
                c, m, ev, panels = fields(v)
                assert x[2] == ev[: len(x[2])] and x[3] == panels[: len(x[3])]
                assert [[r[0], r[1], r[4], r[5]] for r in c] == [[r[0], r[1], r[4], r[5]] for r in x[0]]
                assert len({r[0] for r in c}) == len(c)
                if len(ev) == len(x[2]):
                    assert (c, m) == (x[0], x[1])
                    return None
                diff = [[r[0], *r[2:4], *r[6:]] for old, r in zip(x[0], c, strict=True) if r != old]
                return [diff, m, ev[len(x[2]) :], panels[len(x[3]) :]]

            effects = None
            if k in cur:
                effects = [[int(r[0]), *map(int, r[1:4])] for r in part(target, "EFFECT")]
                assert effects and [r[:4] for r in part(base, "R")] == [r[:4] for r in part(target, "R")]
            yield dict(
                group=tag,
                index=int(k),
                info=ids.setdefault(identity[1], len(ids)),
                control=reason,
                base=x,
                tries=tries,
                full=extra(cheap),
                split=extra(target),
                counts=effects,
            )


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    q, prev, current, without, pilot, out, dest = map(Path, sys.argv[1:])
    data = list(export())
    with dest.open("x", encoding="utf8", newline="\n") as f:
        for r in data:
            f.write(json.dumps(r, separators=(",", ":")) + "\n")
