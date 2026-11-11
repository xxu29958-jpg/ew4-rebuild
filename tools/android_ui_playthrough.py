"""Operate UiPlaythroughProbe through real controls; never seed or patch a game."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import time

PACKAGE = "org.ew4.rebuild.aiperf68"
FILES = "/data/user/0/" + PACKAGE + "/files"


class Client:
    def __init__(self, adb, serial, output):
        self.adb_path = str(adb)
        self.serial = serial
        self.output = Path(output)
        self.output.mkdir(parents=True, exist_ok=True)

    def adb(self, *arguments):
        try:
            return subprocess.run([self.adb_path, "-s", self.serial, *map(str, arguments)],
                                  check=True, capture_output=True, timeout=45).stdout
        except subprocess.CalledProcessError as failure:
            detail = failure.stderr.decode("utf8", errors="replace").strip()
            if detail:
                print(f"ADB {self.serial} failed: {detail}", file=sys.stderr, flush=True)
            # Preserve failure and its type; never retry a possibly applied input.
            raise

    def command(self, operation, **arguments):
        request = dict(id=time.time_ns() // 1000, op=operation, **arguments)
        temporary = self.output / "ui-request.json"
        temporary.write_text(json.dumps(request, ensure_ascii=False), encoding="utf8")
        self.adb("push", temporary, FILES + "/ui-request.tmp")
        self.adb("shell", "mv", FILES + "/ui-request.tmp", FILES + "/ui-request.json")
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            try:
                result = json.loads(self.adb("exec-out", "cat", FILES + "/ui-response.json"))
                if result.get("id") == request["id"]:
                    break
            except (subprocess.CalledProcessError, json.JSONDecodeError):
                pass
            time.sleep(.05)
        else:
            raise TimeoutError("UI response missing; do not repeat a possibly accepted click: " + str(request))
        if operation != "state":
            with (self.output / "ui-commands.jsonl").open("a", encoding="utf8") as log:
                log.write(json.dumps({"request": request, "response": result}, ensure_ascii=False) + "\n")
        if "error" in result:
            raise RuntimeError(result["error"])
        return result

    def ready(self, timeout=45):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            state = self.command("state")["state"]
            if not state["busy"] and not state["presenting"] and not state["starting"]:
                return state
            time.sleep(.1)
        raise TimeoutError("Display transaction or animation did not finish: " + str(state))

    def click(self, label, prefix=False):
        return self.command("click", label=label, prefix=prefix)

    def checkpoint(self, name):
        output = self.output / name
        output.mkdir(exist_ok=False)
        paths = []
        directory = FILES + "/career/"
        existing = set(self.adb("shell", "find", directory, "-maxdepth", "1", "-type", "f")
                       .decode("utf8").splitlines())
        for slot in ("slot-a.ew4save", "slot-b.ew4save"):
            if directory + slot not in existing:
                continue  # A newly created career has only its first committed slot.
            path = output / slot
            data = self.adb("exec-out", "cat", directory + slot)
            path.write_bytes(data)
            # exec-out can return status zero with cat's error text as stdout.
            # Never interpret that text as a save generation. The host decoder
            # still validates the complete record and checksum for comparisons.
            if len(data) < 24 or data[:8] != b"EW4CPPC\0":
                raise RuntimeError("Captured career record has an invalid header: " + str(path))
            paths.append(path)
        if not paths:
            raise RuntimeError("No committed career slots to checkpoint")
        latest = max(paths, key=lambda p: struct.unpack_from("<Q", p.read_bytes(), 12)[0])
        (output / "identity.json").write_text(json.dumps({
            "latest": str(latest), "sha256": hashlib.sha256(latest.read_bytes()).hexdigest()
        }, indent=2), encoding="utf8")
        return latest

    def screenshot(self, name):
        result = self.command("screenshot", name=name)
        self.adb("pull", FILES + "/" + result["screenshot"], self.output / result["screenshot"])
        return result


class Playthrough:
    def __init__(self, client, trace, assets, name):
        self.client = client
        with Path(trace).open(newline="") as stream:
            self.rows = list(csv.DictReader(stream, delimiter="\t"))
        if not self.rows:
            raise ValueError("A nonempty input trace is required")
        supported = {"ack", "move", "attack", "card", "end", "elimination"}
        if any(row["kind"] not in supported for row in self.rows):
            raise ValueError("This UI runner does not support every trace operation; inspect before playing")
        self.catalog = json.loads((Path(assets) / "visual/catalog.json").read_text(encoding="utf8"))["purchaseCards"]
        self.name = name
        self.accepted = client.output / (name + "-accepted.tsv")
        self.pending = client.output / (name + "-pending.json")
        self.progress = client.output / (name + "-ui-progress.json")

    def select(self, tile):
        state = self.client.ready()
        if state["selected"] != tile:
            self.client.click("地块 " + str(tile) + " ", prefix=True)
            state = self.client.ready()
        if state["selected"] != tile:
            raise RuntimeError("Tile selection was not applied: " + str(state))
        return state

    def purchase(self, card, tile):
        state = self.select(tile)
        quote = next(row for row in state["cards"] if row[0] == card)
        if quote[6] != 1:
            raise RuntimeError("Purchase is not currently legal: " + str(quote))
        if card >= 44:
            label = {44: "建筑升级", 45: "训练", 46: "运输船"}[card]
            self.client.click(label)
            self.client.click("确认" + label + " ", prefix=True)
            return
        definition = self.catalog[str(card)]
        army = int(definition["armyType"])
        group = ("修建设施" if card >= 41 else "修建要塞" if card >= 37 else
                 "招募步兵" if army < 6 else "招募骑兵" if army < 10 else
                 "招募炮兵" if army < 14 else "招募舰船")
        self.client.click(group)
        title = definition["title"]
        for attempt in range(5):
            nodes = self.client.command("dump")["nodes"]
            matches = [n for n in nodes if n["label"].startswith(title + " ") or n["label"] == title]
            if len(matches) != 1:
                raise RuntimeError("Expected one unit selector: " + str(matches))
            node = matches[0]
            grade = (" 编队 " + str(int(definition["grade"]) + 1) + " "
                     if definition["type"] == "recruit" else None)
            if node["selected"] and (grade is None or grade in node["label"]):
                break
            self.client.click(node["label"])
        else:
            raise RuntimeError("Requested card grade was not selected: " + str(card))
        self.client.click("确认购买")

    def wait_row(self, row):
        deadline = time.monotonic() + 180
        last_report = 0
        while time.monotonic() < deadline:
            state = self.client.command("state")["state"]
            same = state.get("round") == int(row["round"]) and state.get("countryId") == int(row["country"])
            settled = not state["busy"] and not state["presenting"]
            kind = row["kind"]
            expected = (state.get("prompt") == 3 if kind == "elimination" else
                        state.get("prompt", 0) != 0 if kind == "ack" else
                        state.get("prompt", 0) == 0 and not state.get("ai", False))
            if same and settled and expected:
                return state
            if state.get("ended", -1) >= 0:
                raise RuntimeError("Battle ended before requested input: " + str(row))
            if time.monotonic() - last_report > 20:
                print("Waiting", row["step"], kind, "actual", state.get("round"),
                      state.get("countryId"), state.get("prompt"), flush=True)
                last_report = time.monotonic()
            time.sleep(.15)
        raise TimeoutError("Trace boundary not reached: " + str(row) + " " + str(state))

    def wait_victory(self, timeout=180):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            state = self.client.command("state")["state"]
            if not state["busy"] and not state["presenting"] and not state["starting"]:
                if state.get("ended") == 1:
                    return state
                if state.get("ended") == 0 or state.get("prompt", 0) != 0 or not state.get("ai", False):
                    raise RuntimeError("Completed inputs require another action or did not win: " + str(state))
                # A computer turn can be idle between its scheduled callbacks.
                # Do not treat that display boundary as the final battle result.
            time.sleep(.15)
        raise TimeoutError("Final AI continuation did not settle: " + str(state))

    def run(self, stop_after=None):
        if self.pending.exists():
            raise RuntimeError("An interrupted UI operation needs state inspection before resuming: " + str(self.pending))
        if not self.accepted.exists():
            with self.accepted.open("x", newline="") as stream:
                csv.DictWriter(stream, fieldnames=self.rows[0].keys(), delimiter="\t").writeheader()
        with self.accepted.open(newline="") as stream:
            prior = list(csv.DictReader(stream, delimiter="\t"))
        normalize = lambda rows: [{key: value or "" for key, value in row.items()} for row in rows]
        if normalize(prior) != normalize(self.rows[:len(prior)]):
            raise RuntimeError("Recorded inputs are not a prefix of this trace")
        for index in range(len(prior), len(self.rows)):
            if stop_after is not None and index >= stop_after:
                print("Stopped at a completed input boundary", index, flush=True)
                return
            row = self.rows[index]
            state = self.wait_row(row)
            self.pending.write_text(json.dumps({"index": index, "row": row, "before": state},
                                               ensure_ascii=False, indent=2), encoding="utf8")
            kind = row["kind"]
            if kind == "ack":
                nodes = self.client.command("dump")["nodes"]
                matches = [n for n in nodes if n["clickable"] and n["enabled"] and
                           (n["label"] in ("继续回合", "确认国家灭亡") or
                            n["label"].startswith(("剧情 ", "将领发言 ")))]
                if len(matches) != 1:
                    raise RuntimeError("Expected one prompt control: " + str(matches))
                self.client.click(matches[0]["label"])
            elif kind in ("move", "attack"):
                source, target = int(row["source"]), int(row["target"])
                state = self.select(source)
                if target not in state["moves" if kind == "move" else "targets"]:
                    raise RuntimeError("Trace action is not legal in the actual UI state: " + str(row))
                self.client.click("地块 " + str(target) + " ", prefix=True)
            elif kind == "card":
                self.purchase(int(row["card"]), int(row["target"]))
            elif kind == "end":
                self.client.click("结束回合")
            # Elimination is an observed prompt; the following ack is a separate actual input.
            self.client.ready()
            with self.accepted.open("a", newline="") as stream:
                csv.DictWriter(stream, fieldnames=self.rows[0].keys(), delimiter="\t").writerow(row)
            self.pending.unlink()
            self.progress.write_text(json.dumps({"accepted": index + 1, "total": len(self.rows),
                "last": row, "state": self.client.command("state")["state"]}, ensure_ascii=False, indent=2), encoding="utf8")
            print("Accepted", index + 1, "/", len(self.rows), "round", row["round"], kind,
                  row["source"], row["target"], flush=True)
        state = self.wait_victory()
        final = self.client.checkpoint("android-" + self.name + "-won")
        self.client.screenshot(self.name + "-victory")
        print("ACTUAL UI WON", state, "career", final, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", required=True, type=Path)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--output", required=True, type=Path)
    commands = parser.add_subparsers(dest="operation", required=True)
    for name in ("dump", "state", "stop"):
        commands.add_parser(name)
    click = commands.add_parser("click")
    click.add_argument("label")
    click.add_argument("--prefix", action="store_true")
    for name in ("checkpoint", "screenshot"):
        commands.add_parser(name).add_argument("name")
    play = commands.add_parser("play")
    play.add_argument("trace", type=Path)
    play.add_argument("assets", type=Path)
    play.add_argument("name")
    play.add_argument("--stop-after", type=int)
    args = parser.parse_args()
    client = Client(args.adb, args.serial, args.output)
    if args.operation == "play":
        Playthrough(client, args.trace, args.assets, args.name).run(args.stop_after)
    elif args.operation == "checkpoint":
        print(client.checkpoint(args.name))
    elif args.operation == "screenshot":
        print(json.dumps(client.screenshot(args.name), ensure_ascii=False))
    elif args.operation == "click":
        print(json.dumps(client.click(args.label, args.prefix), ensure_ascii=False))
    else:
        print(json.dumps(client.command(args.operation), ensure_ascii=False))


if __name__ == "__main__":
    main()
