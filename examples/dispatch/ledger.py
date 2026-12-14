"""Audit Relay's recorded allocation. Read only, no solver or match execution."""
from collections import Counter
from math import isqrt

from strategy_lab import artifacts, panels

LIMIT = 96
ORDINARY = 8
RESERVED = ORDINARY + isqrt(LIMIT) // 2 + 1
REPLIES = 2
CAP = 1 + 3 * REPLIES
SINGLE, TREE, STAGED = "single_or_non_ismcts", "ismcts_ucb", "staged_shared_panel_ply4"
PANEL_COLUMNS = ("turn", "phase", "draw", "size", "complete")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def totals(actions, summary):
    modes = Counter(a["mode"] for a in actions)
    checks = dict(high=max(int(a["nodes"]) for a in actions),
                  single=modes[SINGLE], tree=modes[TREE], staged=modes[STAGED],
                  depth4=sum(int(a["depth"]) >= 4 for a in actions),
                  extra=sum(int(a["extra_offered"]) for a in actions),
                  selected=sum(int(a["extra_won"]) for a in actions))
    require(all(summary[k] == v for k, v in checks.items()), "allocation summary")


def fields(row, names):
    return tuple(int(row[k]) for k in names.split())


def charge(t):
    return int(t["after"]) - int(t["before"])


def tree_visits(roots, trials, actor):
    # With an optional entry, ordinary samples advance on their own clock.
    visited = Counter()
    ordinary = 0
    for iteration, t in enumerate(trials):
        offer = int(t["offer"])
        require(0 <= offer < len(roots), "unrecognized tree participant")
        extra = roots[offer]["extra"] == "1"
        require(fields(t, "phase cached draw") == (2, 0, iteration if extra else ordinary),
                "tree sample sequence")
        ordinary += not extra
        require(1 <= charge(t) <= CAP and t["complete"] in ("0", "1"), "tree trial")
        if t["complete"] == "1":
            visited[offer] += 1
        else:
            require(t["after"] == t["limit"], "unsupported truncation")
    for i, root in enumerate(roots):
        depth = int(root["depth"])
        stage = 1 if not visited[i] else 3 if depth == 4 else 2
        require(1 <= depth <= 4 and fields(root, "visits effective stage") ==
                (visited[i], visited[i], stage), "tree visits")
    require(int(actor["finalists"]) == len(visited) > 0, "tree selection pool")
    return list(visited)


def staged(action, roots, trials, groups, ordered, limit, summary):
    # With eight ordinary entries, at least five challengers and 83 after
    # screening, exactly one contender draw fits the two-draw policy.
    contenders = [i for i in ordered if roots[i]["stage"] in ("2", "3")]
    final = [i for i in contenders if roots[i]["stage"] == "3"]
    k, draws = fields(action, "finalists draws")
    require(5 <= len(contenders) <= 7 and 2 <= k == len(final) <= 4 and 1 <= draws <= 64,
            "unsupported finalist schedule")
    expected = [(3, 0, len(contenders), 1)] + [(4, draw, k, 1) for draw in range(draws)]
    require([fields(g, "phase draw size complete") for g in groups] == expected, "panel sequence")
    for i, root in enumerate(roots):
        metrics = ((3, 4, draws, draws + 2) if i in final else
                   (2, 3, 1, 2) if i in contenders else (1, 1, 1, 1))
        require(fields(root, "stage depth effective visits") == metrics, "stage coverage")
    require(len(trials) == len(contenders) + k * draws, "missing or surplus participant")
    cursor = iter(trials)

    def costs(pool, phase, draw, cached, low, high):
        bill = []
        for offer in pool:
            t = next(cursor)
            require(fields(t, "phase draw cached offer complete limit") == (phase, draw, cached, offer, 1, limit),
                    "wrong participant, sample, cache or limit")
            require(low <= charge(t) <= high, "invalid transition charge")
            bill.append(charge(t))
        return tuple(bill)

    challenge = costs(contenders, 3, 0, 1, 0, 2 * REPLIES)
    upgrade = costs(final, 4, 0, 3, 0, REPLIES)
    require(sum(challenge) == int(action["contender"]), "contender fees")
    # Start after draw zero has been upgraded. Cached work is never priced
    # as fresh, nor are unused slots refunded to the simulation cursor.
    opening = limit - len(roots) - sum(challenge) - sum(upgrade)
    charges = tuple(costs(final, 4, draw, 0, 1, CAP) for draw in range(1, draws))
    inputs = ("rules", "source", "model", "network", "map_key", "seed", "first", "left", "right", "config")
    case = artifacts.fingerprint([summary[k] for k in inputs] +
                                 [action[k] for k in ("before", "side", "turn", "view")])
    stream = artifacts.fingerprint([action["view"], "draw", 1])
    model = panels.Panel(case, stream, tuple(roots[i]["loads"] for i in final),
                         LIMIT, 63, k * 9, "probe", item_cap=CAP)
    paid = panels.Prefix(model, opening, charges, "limit" if draws == 64 else "gate")
    require(paid.balance == limit - int(action["nodes"]), "suffix charges")
    return final, paid


def schedule(action, roots, trials, groups, summary):
    """Reconcile a generated (not external) decision under Relay rules v1."""
    n = len(roots)
    require(summary["rules"] == "relay.1" and 1 <= n <= ORDINARY + 1, "unknown portfolio")
    extra = sum(r["extra"] == "1" for r in roots)
    require(extra == int(action["extra_offered"]) <= 1 and 1 <= n - extra <= ORDINARY, "root roles")
    mode = SINGLE if n == 1 else STAGED if n - extra > LIMIT // 13 else TREE
    require(action["mode"] == mode, "wrong scheduler")
    keys = []
    for i, r in enumerate(roots):
        require(r["offer"] == str(i) and r["extra"] in ("0", "1") and r["won"] in ("0", "1"), "root slot")
        loads = tuple(map(int, r["loads"].split(",")))
        require(len(loads) == 3 and ",".join(map(str, loads)) == r["loads"], "noncanonical manifest")
        keys.append(loads)
    ordered = sorted(range(n), key=keys.__getitem__)
    limit = LIMIT - (RESERVED - n if mode == STAGED else 0)
    require(len(trials) >= n and int(action["screen"]) == n, "screen charges")
    for i, t in zip(ordered, trials[:n]):
        require(fields(t, "phase draw offer cached complete limit") == (0, 0, i, 0, 1, limit)
                and charge(t) == 1 and t["value"] == roots[i]["base"], "screen order or value")
    paid = None
    if mode == STAGED:
        eligible, paid = staged(action, roots, trials[n:], groups, ordered, limit, summary)
    else:
        require(not groups and fields(action, "draws contender") == (0, 0), "unexpected common panel")
        if mode == SINGLE:
            require(len(trials) == 1 and action["finalists"] == "0" and
                    fields(roots[0], "stage depth effective visits") == (1, 1, 1, 0), "single screen")
            eligible = ordered
        else:
            eligible = tree_visits(roots, trials[n:], action)
    require(int(action["depth"]) == max(int(r["depth"]) for r in roots), "search horizon")
    best = min(eligible, key=lambda i: (-int(roots[i]["total"]), -int(roots[i]["base"]), keys[i]))
    require(str(best) == action["winner"] and roots[best]["won"] == "1" and
            roots[best]["extra"] == action["extra_won"], "unmatched winning offer")
    return paid
