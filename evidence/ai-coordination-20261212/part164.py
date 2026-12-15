"""Follow only changed commitments and fixed controls until authority changes."""
from pathlib import Path
import sys


def prepare():
    if not __debug__:
        raise RuntimeError("checks required")
    if __name__ == "__main__":
        root = Path(sys.argv.pop(1)).resolve()
        sys.path[:0] = [str(Path(__file__).resolve().parent), str(root), str(root.parents[1] / "tools")]


prepare()
from start145 import table
from run147 import run
from state147 import read as states
from run164 import obtain


def focus(data, controls):
    change = {k for k,a in data["base"].items() if data["both"][k].chosen != a.chosen}
    return change | controls


def subset(q, keys):
    target = q / "follow"
    (target / "96").mkdir(parents=True)
    with (target / "inputs.txt").open("x",encoding="utf-8",newline="\n") as f:
        f.writelines("\t".join(i)+"\n" for i in table(q/"inputs.txt") if i[0] in keys)
    for fn in ["trace.tsv","detail.tsv"]:
        with (q/"96"/fn).open(encoding="utf-8") as src, (target/"96"/fn).open("x",encoding="utf-8",newline="\n") as dst:
            keep = False
            for line in src:
                r = line.split("\t")
                if fn == "trace.tsv":
                    keep = r[0] == "key" or r[0] in keys
                elif r[0] == "I":
                    keep = r[1] in keys
                if keep:
                    dst.write(line)
    return target


def follow(b, original, rootfile, q, earlier, assets):
    data, cash, thin, controls, before, after, roots = obtain(b, original, rootfile, q)
    keys = focus(data,controls)
    base,_ = states(earlier,b)
    for k in keys:
        assert base[k]["J"][0].digest == data["base"][k].brief[27]
    target = subset(q,keys)
    run(target,assets,target,q/"country.exe")
    now,_ = states(target,target)
    for k in controls:
        assert now[k] == base[k], k
    print(len(keys),len(controls),sum(len(x["A"]) for x in now.values()))


if __name__ == "__main__":
    follow(*map(Path, sys.argv[1:]))
