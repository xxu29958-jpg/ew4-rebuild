"""New offline observations for checkpoint and completion-order effects."""
import json
from pathlib import Path
import sys
import threading
sys.path.insert(0, str(Path.cwd() / "tools"))
import map_elites_doctrines as me


def completion(workers):
    a = me.MapElitesArchive(grid_bins=2)
    released = threading.Event()

    def equal_value(g, eid):
        if workers > 1:
            if eid == 1:
                if not released.wait(timeout=2):
                    raise RuntimeError("second evaluation did not start")
                # Intentionally hold the first result until the second has completed.
                threading.Event().wait(0.05)
            else:
                released.set()
        return [0.1, 0.2], 0.0, {"slot": eid}

    me.run_map_elites(equal_value, a, n_init=2, n_generations=0, max_workers=workers, seed=83)
    return a.cells["0,0"]["meta"]["slot"]


def restart(checkpoint):
    def run(split):
        a = me.MapElitesArchive(grid_bins=4)
        genomes = []

        def evaluate(g, eid):
            genomes.append(g)
            return [g[0] / 200, g[1] / 200], sum(g), {"trial": eid}

        opts = dict(n_init=6, batch_size=3, seed=83)
        me.run_map_elites(evaluate, a, n_generations=1 if split else 2, **opts)
        if split:
            a.save(checkpoint)
            a = me.MapElitesArchive.load(checkpoint)
            me.run_map_elites(evaluate, a, n_generations=1, **opts)
        return genomes

    control, resumed = run(False), run(True)
    if len(control) != 12 or len(resumed) != 12:
        raise ValueError("budget mismatch")
    return [(i + 1, a, b) for i, (a, b) in enumerate(zip(control, resumed)) if a != b]


if __name__ == "__main__":
    print(json.dumps({"winner_serial": completion(1), "winner_parallel": completion(2),
                      "changed_proposals": restart(Path(sys.argv[1]))}))
