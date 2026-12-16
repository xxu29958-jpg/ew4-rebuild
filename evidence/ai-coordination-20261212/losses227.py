"""Check exact differences between realized outcomes of two Relay orders.
Pass the --deferred-detail text. The second argument exports the selected
public controls only. Closed test input names and orders stay local.
"""

import json
from pathlib import Path
import sys


def extract(lines):
    games = {}
    switched = positive = negative = repeat = 0
    delta = [0] * 8
    current = None
    for row in lines:
        tag, *vals = row.split()
        if tag == "case":
            net, key = vals
            pair = (net, int(key))
            if pair in games:
                raise ValueError("duplicate scenario")
            current = games[pair] = []
        elif tag == "shared":
            _, a, b = vals
            if current is None or a == b:
                raise ValueError("not a distinct order")
            repeat += 1
        elif tag == "change":
            turn, who, a, b, *out = vals
            if a == b or not 0 <= int(turn) < 16 or int(who) not in (0, 1):
                raise ValueError("invalid change")
            if len(out) != 16:
                raise ValueError("invalid account")
            x = list(map(int, out))
            diff = [y - v for v, y in zip(x[:8], x[8:], strict=True)]
            gain = diff[0] - diff[4]
            delta = [u + v for u, v in zip(delta, diff, strict=True)]
            positive += gain > 0
            negative += gain < 0
            switched += 1
            if current is None or (current and int(current[-1][0]) >= int(turn)):
                raise ValueError("order")
            current.append([int(turn), int(who), a, b, *x])
        elif tag == "shifts":
            data = [tag, *vals]
            stats = dict(zip(data[::2], map(int, data[1::2]), strict=True))
        elif tag == "deferred":
            if (
                vals[::2][:3] != ["switches", "gains", "losses"]
                or vals[6] != "chooser"
                or vals[11] != "other"
            ):
                raise ValueError("schema")
            if list(map(int, vals[1:6:2] + vals[7:11] + vals[12:])) != [switched, positive, negative, *delta]:
                raise ValueError("aggregate differences")
        else:
            raise ValueError(tag)
    if repeat != stats["reused_tails"] or stats["shifts"] != 16 * len(games):
        raise ValueError("missing game")
    stats.update(switches=switched, gains=positive, losses=negative, chooser=delta[:4], other=delta[4:])
    return stats, [[*k, v] for k, v in games.items()]


if __name__ == "__main__":
    path = Path(sys.argv[1])
    text = path.read_text("utf8").splitlines()
    result, games = extract(text)
    if len(sys.argv) > 2:
        if set(k for _, k, _ in games) != set(range(27001, 27009)):
            raise ValueError("public controls only")
        with Path(sys.argv[2]).open("x", encoding="utf8", newline="\n") as f:
            f.write("\n".join(text) + "\n")
    print(json.dumps(result, sort_keys=True))
