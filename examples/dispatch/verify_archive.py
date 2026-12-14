"""Recompute the published selection and tournament from complete ledgers, with zero simulator calls."""
from __future__ import annotations

import argparse
import hashlib
import json
import math
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from adapter import ROOT, decode, normalized_sha, require, source_sha
import fit
import study
from strategy_lab import artifacts

FROZEN = "11b5e687bdf88f261cb82d0d532dae171b5723e60063dc8755c71737d5b02541"
HASHES = {
    "selection.json": "de5f47817bcfd5dcc84b0acb73f0b4e63c5a977ebbc2a1c0a534872c2f2a0008",
    "tune.tsv": "9d939b35e4b604733294e9d6bc7052f5951dc04d85f4eb69da6443c622ad27f2",
    "held.tsv": "9c9e5688e1d11727040c62bcc41f60dca50fe2d83a77b0759069671e41efa2c8",
    "results.json": "a4f0785850309ee2f5e64fe1a303e71b1b84d1a0817d33296a42bbdd65024c81",
    "fit.json": "19ad671cde4b6e17531c6818739dd3645ad8463533d6052fdd06cbedb78f9aee",
}


def saved(directory, name):
    data = (directory / ("relay90-" + name)).read_bytes().replace(b"\r\n", b"\n")
    if name in HASHES:
        require(hashlib.sha256(data).hexdigest() == HASHES[name], f"altered {name}")
    return data


def groups(data):
    header, *samples = data.splitlines(keepends=True)
    key, headings = header.split(b"\t", 1)
    require(key == b"run" and headings.endswith(b"\n"), "wrong ledger")
    result = {}
    for line in samples:
        tag, record = line.split(b"\t", 1)
        result.setdefault(tag.decode("ascii"), bytearray(headings)).extend(record)
    return result


class Comparison:
    """Only recomputed floating-point aggregates may differ, never the inputs."""

    def __init__(self, exact):
        self.limit = 0 if exact else 1e-12
        self.changed = 0
        self.maximum = 0.

    def check(self, left, right, path):
        require(type(left) is type(right), f"changed type {path}")
        if isinstance(left, dict):
            require(left.keys() == right.keys(), f"changed fields {path}")
            for key in left:
                self.check(left[key], right[key], f"{path}/{key}")
        elif isinstance(left, list):
            require(len(left) == len(right), f"changed length {path}")
            for i, value in enumerate(left):
                self.check(value, right[i], f"{path}/{i}")
        elif isinstance(left, float):
            require(math.isfinite(left) and math.isfinite(right), f"non-finite {path}")
            if left.hex() != right.hex():
                delta = abs(left - right)
                require(self.limit > 0 and delta <= self.limit, f"changed metric {path}")
                self.maximum = max(self.maximum, delta)
                self.changed += 1
        else:
            require(left == right, f"changed data {path}")


class Archive(study.Study):
    def __init__(self, directory, tmp):
        doc = json.loads(saved(directory, "selection.json"))
        require(artifacts.fingerprint(doc["selection"]) == doc["selection_sha256"] == FROZEN, "strategy lock")
        self.design = doc["plan"]
        require(artifacts.fingerprint(self.design) == doc["selection"]["plan"], "plan identity")
        self.build = self.design["build"]
        self.tune, self.test = study.split()
        for name, cells in (("tuning", self.tune), ("test", self.test)):
            require(self.design[name] == [list(c) for c in cells], f"wrong {name} groups")
        self.folder = tmp
        self.verify = False  # Publish only recomputed summaries under tmp. evaluate() has no simulator.
        self.memo = {}
        self.evidence = groups(saved(directory, "tune.tsv"))
        self.reused = 0
        self.registered = doc["selection"]

    def evaluate(self, tag, requests):
        require(tag in self.evidence, "missing or repeated match group")
        rows = decode(self.evidence.pop(tag), requests, self.build)
        self.reused += len(rows)
        return rows

    def tournament(self, directory, policies, comparison):
        require(not self.evidence and self.reused == 1152, "selection incomplete")
        computed = json.loads((self.folder / "selection.json").read_bytes())
        comparison.check(self.registered, computed, "selection")
        require(dict(zip(study.LEAGUE, map(list, policies))) == self.registered["selected"], "changed policies")
        self.evidence = groups(saved(directory, "held.tsv"))
        raw = self.folder / "runs/held-out/results.tsv"
        raw.parent.mkdir(parents=True)
        raw.write_bytes(self.evidence["held-out"])
        previous = json.loads(saved(directory, "results.json"))
        study.assess(self, policies, FROZEN)
        comparison.check(previous, json.loads((self.folder / "results.json").read_bytes()), "results")
        require(not self.evidence and self.reused == 1664, "unreviewed matches")


def verify(directory, strict_source=False, exact=False):
    comparison = Comparison(exact)
    with tempfile.TemporaryDirectory(prefix="relay_read_") as folder:
        frozen = Archive(directory, Path(folder))
        sources_match = (source_sha() == frozen.build["source"] and study.sha() == frozen.design["experiment"])
        if strict_source:
            require(sources_match, "different checkout")
        require(frozen.build["network"] == normalized_sha(HERE / "networks.txt"), "changed network")
        require(frozen.build["model"] == normalized_sha(HERE / "dispatch_model.hpp"), "changed model")
        selected, _ = study.select(frozen)
        frozen.tournament(directory, selected, comparison)
        source, metrics = fit.results((HERE / "events.tsv").read_bytes().replace(b"\r\n", b"\n"))
        previous = json.loads(saved(directory, "fit.json"))
        previous.pop("parity")  # The compiled predictor is tested separately by relay_fit.
        require(source == (HERE / "dispatch_model.hpp").read_text(encoding="utf8"), "different trained model")
        comparison.check(previous, json.loads(json.dumps(metrics, allow_nan=False)), "fit")
        print("floating differences", comparison.changed, "max absolute", comparison.maximum)
        print("Archived inputs verified, same source snapshot" if sources_match else
              "Archived outcomes reproduced with different sources. Binary equivalence is unverified.")
        print("training trips and holdouts 2385, matched selection 1152, tournament 512, simulator calls 0")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, default=ROOT / "evidence/ai-coordination-20261212")
    parser.add_argument("--strict-source", action="store_true")
    parser.add_argument("--exact-floats", action="store_true")
    a = parser.parse_args()
    verify(a.archive, a.strict_source, a.exact_floats)
