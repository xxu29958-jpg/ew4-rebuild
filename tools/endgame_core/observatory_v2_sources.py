"""Committed native records and content-addressed evidence for Observatory v2."""

from __future__ import annotations

import base64
import csv
from functools import cached_property
import gzip
import hashlib
import io
import json
from pathlib import Path

from .io_and_identity import _folder_campaign_identity
from .settlement_witness import integer, settlement_witness


class Gap(ValueError):
    def __init__(self, detail, code="missing_witness_reason"):
        super().__init__(detail)
        self.code = code


def canonical(value):
    return json.dumps(
        value, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False
    ).encode("utf-8")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def file_ref(path):
    path = Path(path).resolve()
    with path.open("rb") as stream:
        return {"path": str(path), "sha256": hashlib.file_digest(stream, "sha256").hexdigest()}


def evidence(label, value, output=None):
    data = canonical(value)
    if output is None:
        packed = gzip.compress(data, mtime=0)
        return {
            "path": "data:application/gzip;base64," + base64.b64encode(packed).decode(),
            "sha256": digest(packed),
        }
    path = Path(output) / (label + "-" + digest(data) + ".json")
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or digest(path.read_bytes()) != digest(data):
        import tempfile

        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as handle:
            handle.write(data)
        Path(handle.name).replace(path)
    return {"path": str(path.resolve()), "sha256": digest(data)}


def number(row, field, minimum=None):
    n = integer(row.get(field))
    if n is None or (minimum is not None and n < minimum):
        raise Gap(f"{row.get('_ref', 'row')}.{field} lacks a valid integer")
    return n


def mark(value, numerator=None, denominator=None, **support):
    return dict(value=value, numerator=numerator, denominator=denominator, support=support, reasons=[])


def ratio(n, d, **support):
    cell = mark(n / d if d else None, n, d, **support)
    if not d:
        cell["reasons"].append({"code": "no_opportunity", "detail": "closed denominator is zero"})
    return cell


def missing(detail, code="missing_witness_reason"):
    return dict(
        value=None,
        numerator=None,
        denominator=None,
        support={},
        reasons=[dict(code=code, detail=str(detail))],
    )


class Ledger:
    def __init__(self, root, name):
        self.path = root / name
        self.name = name
        self.rows = []
        self.columns = set()
        self.bad = []
        self.sha = None
        self.ended = False
        if not self.path.is_file():
            return
        raw = self.path.read_bytes()
        self.sha = digest(raw)
        self.ended = raw.endswith(b"\n")
        committed = raw[: raw.rfind(b"\n") + 1]
        try:
            reader = csv.DictReader(io.StringIO(committed.decode("utf-8-sig"), newline=""), delimiter="\t")
            header = reader.fieldnames or []
            if len(set(header)) != len(header):
                self.bad.append("duplicate header")
                return
            self.columns = set(header)
            for row in reader:
                if None in row or None in row.values():
                    self.bad.append(reader.line_num)
                    continue
                row["_ref"] = f"{name}#L{reader.line_num}"
                self.rows.append(row)
        except (UnicodeError, csv.Error) as exc:
            self.bad.append(str(exc))

    def require(self, fields):
        absent = set(fields.split()) - self.columns
        if absent:
            raise Gap(f"{self.name} missing columns {', '.join(sorted(absent))}")
        return self.rows


class Run:
    def __init__(self, folder, config=None):
        self.folder = Path(folder).resolve()
        self.config = config or {}
        self.tables = {}
        self.probe_dir = "probes" if (self.folder / "probes").is_dir() else "probe"
        self.exp = {}
        exp = self.table("experiment").require("seat seed scenario observation_rounds tuning")
        if len(exp) != 1:
            raise Gap("experiment.tsv requires one committed identity")
        self.exp = exp[0]
        self.seat = number(self.exp, "seat", 0)
        self.seed = number(self.exp, "seed", 0)
        self.id = self.config.get(
            "run_id", self.folder.parent.name if self.folder.name in ("on", "off") else self.folder.name
        )
        self.identity = _folder_campaign_identity(self.folder, self.seat)
        if self.identity.get("sidecar_conflict"):
            raise Gap(self.identity["sidecar_conflict"], "identity_conflict")
        self.open = self.identity.get("init_round") or 1
        saved = self.identity.get("_final_save") or {}
        self.stop = number(self.exp, "observation_rounds", 1) + 1
        self.cutoff = self.stop
        if self.open <= saved.get("round", self.stop) < self.stop and saved.get("player_won") is not None:
            self.cutoff = saved["round"]
            self.stop = self.cutoff + 1
            proof = self.settlement
            if proof.played:
                self.stop = proof.played[-1] + 1
        self.roster = tuple(self.identity.get("snapshot_seats") or self.config.get("roster") or range(32))
        self.cache = {}

    @cached_property
    def settlement(self):
        return settlement_witness(self.folder, self.seat, self.identity)

    @property
    def rounds(self):
        return range(self.open, self.stop)

    def table(self, name):
        if name.startswith("probe/"):
            name = self.probe_dir + name[5:]
        name += ".tsv"
        if name not in self.tables:
            self.tables[name] = Ledger(self.folder, name)
        return self.tables[name]

    def sealed(self, name):
        t = self.table(name)
        expected = self.config.get("ledger_sha256", {}).get(t.name)
        return bool(expected and t.sha == expected and t.ended and not t.bad)

    def require_seal(self, name, seat=None):
        if self.sealed(name):
            return
        tab = self.table(name)
        if seat is not None:
            expected = self.config.get("domain_sha256", {}).get(tab.name, {}).get(str(seat))
            if expected:
                rows = [
                    {k: v for k, v in r.items() if k != "_ref"}
                    for r in tab.rows
                    if r.get("seat") == str(seat)
                ]
                if digest(canonical(rows)) == expected:
                    return
        raise Gap(
            f"{tab.name} has no matching complete ledger for {self.id} seat={seat} R{self.open}..{self.stop - 1}"
        )

    def snapshot(self, name, seat, rnd, fields):
        tab = self.table(name)
        tab.require("seat round " + fields)
        key = ("index", name)
        if key not in self.cache:
            index = {}
            for row in tab.rows:
                k = integer(row.get("seat")), integer(row.get("round"))
                index[k] = None if k in index else row
            self.cache[key] = index
        result = self.cache[key].get((seat, rnd))
        if not result:
            raise Gap(f"{tab.name} seat={seat} R{rnd} missing or duplicate snapshot")
        return result

    @property
    def binding(self):
        exp = self.exp
        initial = self.identity.get("initial_save_sha256")
        if self.identity.get("init_round") is None:
            synth = self.folder / "initial.ew4save"
            if not (
                exp.get("content") == "synth"
                and synth.is_file()
                and synth.read_bytes() == f"EW4SYNTH:{self.seed}:{self.seat}".encode()
            ):
                initial = None
        return dict(
            seed=self.seed,
            seat=self.seat,
            initial=initial,
            scenario=exp["scenario"],
            content=exp.get("content"),
            window=[self.open, self.stop],
            player=exp.get("player_policy"),
            enemy=exp.get("enemy_policy"),
            steady=exp.get("steady"),
            domination=exp.get("domination"),
            advisor_seed=integer(exp.get("advisor_seed", self.config.get("advisor_seed"))),
            tuning=exp["tuning"],
            budget=self.config.get("budget"),
            role=self.config.get("role", "focal"),
        )
