"""Extract only eligible plans and their paid columns. No game or model call."""
from pathlib import Path
from hashlib import sha256
import json
import sys

if not __debug__:
    raise RuntimeError("enable checks")
repo, ship, market, dest = map(Path, sys.argv[1:])
sys.path[:0] = [str(repo/"examples/dispatch"), str(repo/"tools")]
from contracts import decode


def delivery(text):
    header = None
    data = []
    for line in text.splitlines() + ["end"]:
        kind, *fields = line.split()
        if kind in ("D", "end"):
            if header is not None and header[5] == "1":
                case, treatment, (run, book) = decode(header, terms)
                assert treatment
                if len(book) >= 5:
                    s = run.support()
                    entries = []
                    for t, *values in terms:
                        if t != "O":
                            continue
                        (i, load, carrier, fee, valid, stage, visits, cost, won, base, mean,
                         tail, score, freight, left, signed, after) = values
                        k = (load, carrier)
                        if k in s.eligible:
                            assert stage == 3 and book[load][carrier] == (fee, freight, after)
                            entries.append([load, carrier, fee, base, score, freight, after, s.values[k]])
                    data.append([*case, *run.decision.case[3:5], sum(run.decision.spent),
                                 run.decision.winner.key, entries])
                else:
                    assert case == ("ridge", 6113)
            header, terms = fields, []
        elif kind not in ("A", "F"):
            terms.append((kind, *map(int, fields)))
    assert len(data) == 127
    return data


def staffing(html):
    db = json.loads(html.split('<script id="data" type="application/json">')[1].split("</script>")[0])
    return [[name, z["wages"], z["cash"], [[o["stall"], o["fee"], o["accepted"], o["choices"][1]["crew"]]
                                          for o in z["offers"]]]
            for name, item in db.items() for group in item["cases"] for z in group if len(z["offers"]) > 1]


def extract():
    a, b = map(lambda f: sha256(f.read_bytes()).hexdigest(), (ship, market))
    assert a == "2fe537b794662f2b237b4b725379bd87f2668c120854d8259ae7102f0fb5941c"
    assert b == "81a578116e659bcf3ecd4f8427e80f89dca2bf7842464da541116978e80f1d60"
    result = dict(source=[a, b], dispatch=delivery(ship.read_text()), fair=staffing(market.read_text(encoding="utf8")))
    with dest.open("x", encoding="ascii", newline="\n") as f:
        print(json.dumps(result, separators=(",", ":")), file=f)


if __name__ == "__main__":
    extract()
