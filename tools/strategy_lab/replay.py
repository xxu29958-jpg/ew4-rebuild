"""Strict, ordered comparisons of recorded decisions or replay events."""
import csv
from itertools import zip_longest
from pathlib import Path

from .artifacts import fingerprint


def read_tsv(path, *, schema=None, allow_empty=False):
    """Reject ambiguous headers, truncated rows and untyped empty traces."""
    with Path(path).open("r", encoding="utf-8-sig", newline="") as source:
        table = csv.DictReader(source, delimiter="\t", strict=True)
        keys = table.fieldnames
        if not keys or not all(keys) or len(set(keys)) != len(keys):
            raise ValueError("ambiguous trace schema")
        if schema is not None and tuple(keys) != tuple(schema):
            raise ValueError("unexpected trace schema")
        rows = []
        for row in table:
            if None in row or None in row.values():
                raise ValueError(f"wrong column count at line {table.line_num}")
            rows.append(row)
    if not rows and not (allow_empty and schema is not None):
        raise ValueError("no trace records")
    return rows


def compare_traces(left, right, *, identity, measured=()):
    """Match unique ordered keys. Bind every field except explicitly excluded measurements.

    The adapter must include all decision inputs, stream states, prompts, actions
    and postconditions that it can observe, and check its own required fields.
    Returns one digest pair per record. Exact equality is representation sensitive.
    """
    identity, measured = tuple(identity), tuple(measured)
    if not identity or len(set(identity + measured)) != len(identity + measured):
        raise ValueError("missing or overlapping comparison keys")
    schema, seen, digests = None, set(), []
    for ordinal, (a, b) in enumerate(zip_longest(left, right)):
        if a is None or b is None:
            raise ValueError(f"missing record at {ordinal}")
        if schema is None:
            schema = set(a)
            if not set(identity + measured) <= schema or not schema.difference(identity + measured):
                raise ValueError("missing identity, measurement or evidence columns")
        if set(a) != schema or set(b) != schema:
            raise ValueError(f"schema drift at {ordinal}")
        key = tuple(a[k] for k in identity)
        if any(x is None or x == "" for x in key) or key in seen:
            raise ValueError(f"empty or repeated identity at {ordinal}")
        if key != tuple(b[k] for k in identity):
            raise ValueError(f"mismatched identity or order at {ordinal}")
        seen.add(key)
        def comparable(row):
            return {k: v for k, v in row.items() if k not in measured}
        first, second = comparable(a), comparable(b)
        pair = fingerprint(first), fingerprint(second)
        if pair[0] != pair[1]:
            changed = sorted(k for k in first if fingerprint(first[k]) != fingerprint(second[k]))
            raise ValueError(f"changed fields at {ordinal}: {changed}")
        digests.append(pair)
    if not digests:
        raise ValueError("no matched observations")
    return digests
