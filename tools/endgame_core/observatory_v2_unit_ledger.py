"""Lossless native I–IV records; summary samples and the full ledger share the same join."""

import base64
from collections import Counter
import gzip
import io
from pathlib import Path
from tempfile import NamedTemporaryFile

from .observatory_v2_probe import probe
from .observatory_v2_sources import canonical, digest


def native_fields(unit, source):
    return dict(
        order_received={**unit["order_received"], "source": source.get("order_source")},
        selection_rationale={**unit["selection_rationale"], "planner_owner": source.get("planner_owner")},
        oep_gate=source.get("oep_gate"),
    )


def ledger(run, plan, output):
    """Bind every physical opportunity key; record duplicate keys, non-unit slots and parse gaps explicitly."""
    p = probe(run)
    if not p.q.columns:
        return dict(file=None, counts={}, missing_witness_reason=f"{p.q.name} not recorded")
    counts = Counter()
    sink = io.BytesIO()
    with gzip.GzipFile(fileobj=sink, mode="wb", compresslevel=1, mtime=0) as stream:

        def emit(kind, data):
            stream.write(canonical(dict(record=kind, **data)) + b"\n")
            counts[kind] += 1

        for key, q in p.qindex.items():
            coords = dict(zip(("step", "round", "country", "ordinal"), key))
            if q is None:
                emit(
                    "unresolved",
                    dict(key=coords, missing_witness_reason=f"{p.q.name} duplicate opportunity key"),
                )
                continue
            if q.get("lead_unit_id") in ("-1", "0"):
                emit("no_unit", dict(key=coords, source=q["_ref"], disposition=q.get("disposition")))
                continue
            try:
                for unit, readout, _ in p.joined(key, q, plan):
                    raw = native_fields(unit, q)
                    emit(
                        "unit_opportunity",
                        dict(
                            unit_opportunity={
                                **unit,
                                "order_received": raw["order_received"],
                                "selection_rationale": raw["selection_rationale"],
                            },
                            readout=readout,
                            oep_gate=raw["oep_gate"],
                        ),
                    )
            except (ValueError, KeyError) as error:
                emit("unresolved", dict(key=coords, source=q["_ref"], missing_witness_reason=str(error)))
        for line in p.q.bad:
            emit(
                "unresolved",
                dict(source=p.q.name, missing_witness_reason=f"uncommitted or malformed row {line}"),
            )
        if not p.q.ended:
            emit("unresolved", dict(source=p.q.name, missing_witness_reason="missing last line terminator"))
    data = sink.getvalue()
    sha = digest(data)
    if output is None:
        path = "data:application/gzip;base64," + base64.b64encode(data).decode("ascii")
    else:
        directory = Path(output)
        directory.mkdir(parents=True, exist_ok=True)
        dest = directory / ("unit-opportunities-" + sha + ".jsonl.gz")
        if not dest.is_file() or digest(dest.read_bytes()) != sha:
            with NamedTemporaryFile(dir=directory, delete=False) as handle:
                handle.write(data)
            Path(handle.name).replace(dest)
        path = str(dest.resolve())
    return dict(
        file=dict(path=path, sha256=sha),
        format="ndjson+gzip",
        counts=dict(counts),
        opportunity_keys=len(p.qindex),
        source=p.q.name,
    )
