"""Decompose existing first evaluations only for strict reserve pairs."""
from collections import defaultdict
from pathlib import Path
import sys
import subprocess
from run147 import source
from read149 import rows


def create(repo, here, dst):
    code = (repo / "src/rules/theater_forward_state.cpp").read_text(encoding="utf-8").splitlines()
    # Add read-only checkpoints after the last update of each component.
    markers = {
        137: (2, "}"), 151: (3, "}"), 157: (4, "initial_own_strength"),
        161: (5, "supply_cut"), 168: (6, "predictive_sigma"),
        182: (7, "}"), 183: (8, "uncommitted"), 186: (9, "}"), 212: (10, "}"),
        235: (11, "}")
    }
    for end, (idx, expect) in markers.items():
        if expect not in code[end-1]:
            raise ValueError(f"score layout changed before line {end}")
        code[end-1] += f"\n        projection151::mark({idx}, score_d);"
    s = "\n".join(code)
    token = "    const int base_world_score = evaluate_abstract_world(world, defs, country, nation);"
    assert s.count(token) == 1
    s = s.replace(token, "    projection151::start(commander_mod, world.command_coordination-commander_mod);\n" + token)
    search = (repo / "src/rules/theater_ismcts.cpp").read_text(encoding="utf-8")
    line = "    ew4::search::run(model, limits, canonical_count, trace);"
    assert search.count(line) == 1
    search = search.replace(line, (here / "details151.inc").read_text(encoding="utf-8"))
    for filename, text in (("read151.cpp", search), ("parts151.cpp", s)):
        with (dst / filename).open("x", encoding="utf-8", newline="\n") as out:
            out.write('#include "marks151.hpp"\n#include "rules/theater_joint_tree.hpp"\n'+text+"\n")


def select(b, sources, out):
    from compare150 import check_control, check_arm, load, read_roots, roles, without
    _, ref = check_control(b)
    active = {k:x for k,x in load(b,"96",list(ref),ref,96,0).items() if x.candidates}
    check_arm(active)
    inputs = read_roots(active, sources / "roots.tsv")
    with out.open("x", encoding="utf8", newline="\n") as f:
        for k, x in active.items():
            if x.summary[3] != "staged_shared_panel_ply4":
                continue
            use = [i for i,c in enumerate(x.candidates) if c[18] in x.eligible]
            for i in use:
                for j in use:
                    if j <= i:
                        continue
                    a, bplan = inputs[k][i][1], inputs[k][j][1]
                    aa, bb = roles(a), roles(bplan)
                    u = [z for z in set(aa)|set(bb) if aa.get(z) != bb.get(z)]
                    if len(u) != 1 or without(a,u[0]) != without(bplan,u[0]):
                        continue
                    av, bv = x.candidates[i], x.candidates[j]
                    print(k,i,j,u[0],int(u[0] in aa),int(u[0] in bb),x.summary[1],x.summary[6],
                          av[10],bv[10],av[14],bv[14],sep="\t",file=f)


def run(out, b, assets, selection):
    wanted = defaultdict(set)
    for k, i, j, *other in rows(selection):
        wanted[k].update([int(i), int(j)])
    assert wanted
    with (out / "slots.tsv").open("x") as f:
        for k, slots in wanted.items():
            for i in sorted(slots):
                f.write(f"{k}\t{i}\n")
    data = [[k, h, ready, path] for k, h, ready, _, _, path in source(b) if k in wanted]
    assert len(data) == len(wanted)
    with (out / "weights.tsv").open("xb") as stream:
        raw = "".join("\t".join(r)+"\n" for r in data).encode()
        subprocess.run([out / "components.exe", assets], input=raw, stdout=stream, cwd=out, timeout=300, check=True)


if __name__ == "__main__":
    if sys.argv[1] == "select":
        select(*map(Path,sys.argv[2:]))
    elif sys.argv[1] == "generate":
        create(Path(sys.argv[2]), Path(__file__).resolve().parent, Path(sys.argv[3]))
    else:
        run(*map(Path, sys.argv[1:]))
