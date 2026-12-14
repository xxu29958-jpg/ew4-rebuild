"""Publish comparable rows from four private renewal observations. No save data is required here."""
import csv
import hashlib
import re
import sys
from pathlib import Path

raw, dest = map(Path, sys.argv[1:3])
arms = {"old": "before", "new": "after", "off_old": "off-old", "off_new": "off-new"}


def digest(blob):
    return hashlib.sha256(blob).hexdigest()


def load(folder, table):
    folders = [raw / folder] if (raw / folder).exists() else [raw / (folder + x) for x in ("-first", "-rest")]
    result = []
    for directory in folders:
        with (directory / (table + ".tsv")).open(encoding="utf8", newline="") as f:
            result.extend(csv.DictReader(f, delimiter="\t"))
    return sorted(result, key=lambda r: (r["game"], int(r["seat"])))


def export(name, entries):
    with (dest / ("renew56-" + name + ".tsv")).open("x", encoding="utf8", newline="") as stream:
        writer = csv.DictWriter(stream, list(entries[0]), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(entries)


def as_bytes(table):
    return ("\t".join(table[0]) + "\n" + "".join("\t".join(r.values()) + "\n" for r in table)).encode()


def changed(row):
    return (row["game"][:5], row["seat"]) in {
        ("g0003", "9"), ("g0022", "15"), ("g0049", "9"), ("g0070", "11")
    }


manifest = []
for name in ("seats", "units", "roots"):
    data = {arm: load(folder, name) for arm, folder in arms.items()}
    assert as_bytes(data["off_old"]) == as_bytes(data["off_new"])
    assert [x for x in data["old"] if not changed(x)] == [x for x in data["new"] if not changed(x)]
    for arm, table in data.items():
        manifest.append(dict(table=name, arm=arm, rows=len(table), digest=digest(as_bytes(table))))
    selected = []
    for arm in ("old", "new", "off_old"):
        for source in data[arm]:
            if name != "seats" and (arm == "off_old" or not changed(source)):
                continue
            row = dict(arm=arm, **source)
            if name == "seats":
                for field in ("battle", "strategy", "platform"):
                    row[field] = digest(row[field].encode())
            selected.append(row)
    export(name, selected)
export("manifest", manifest)
cases = []
for mode in ("ON", "OFF"):
    for batch in ("short", "consumers"):
        text = (raw / (batch + "-" + mode + ".log")).read_text(encoding="utf8")
        rows = re.findall(r"Test\s+#\d+:\s+(\S+)\s+\.+\s+Passed\s+([\d.]+)\s+sec", text)
        assert len(rows) == (2 if batch == "short" else 31) and "100% tests passed" in text
        cases.extend(dict(mode=mode, test=name, seconds=t, result="passed") for name, t in rows)
export("tests", cases)
