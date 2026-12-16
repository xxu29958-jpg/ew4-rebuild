"""Strict, ordered comparisons of recorded decisions or replay events."""
import csv
from collections import Counter
from dataclasses import dataclass
import math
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


@dataclass(frozen=True)
class ReuseAudit:
    """Unordered pairs within (scope, key), never a count of independent trials."""

    proposals: int
    groups: int
    matches: int
    conflicts: int
    unresolved: int
    witnesses: tuple[tuple[int, int], ...]  # First conflicting input ordinals for each failing group.


def _token(value):
    # Avoid bool/int aliasing, signed-zero loss and mutable or lossy user keys.
    if type(value) in (int, str, bytes, bool):
        return type(value), value
    if type(value) is float and math.isfinite(value):
        return float, value.hex()
    if type(value) is tuple:
        return tuple, tuple(_token(x) for x in value)
    raise ValueError("expected finite scalars or tuples")


def audit_reuse(rows):
    """Try to falsify a proposed calculation key on a finite record.

    Each row is (scope, proposal identity, key, observed result or None).
    Scope binds all fixed inputs, perspective, query, version and random
    conditions. Supply complete, typed observations of the same computation.
    Missing observations form unresolved pairs, even if both are missing.
    Repeated keys do not remove proposals. Agreement on this input cannot
    certify reuse outside it, or prove any two plans interchangeable.
    """
    seen, totals, complete, first, counts = set(), Counter(), Counter(), {}, Counter()
    witnesses = []
    matches = conflicts = unresolved = 0
    for ordinal, (scope, identity, key, value) in enumerate(rows):
        if scope in ("", b"", ()) or identity in ("", b"", ()):
            raise ValueError("empty scope or proposal")
        scope = _token(scope)
        proposal = scope, _token(identity)
        if proposal in seen:
            raise ValueError("duplicate proposal in scope")
        seen.add(proposal)
        group = scope, _token(key)
        if value is None:
            unresolved += totals[group]
        else:
            output = _token(value)
            unresolved += totals[group] - complete[group]
            same = counts[group, output]
            matches += same
            conflicts += complete[group] - same
            if not complete[group]:
                first[group] = ordinal
            elif complete[group] != same and group in first:
                witnesses.append((first.pop(group), ordinal))
            counts[group, output] += 1
            complete[group] += 1
        totals[group] += 1
    if not seen:
        raise ValueError("no proposals")
    return ReuseAudit(len(seen), len(totals), matches, conflicts, unresolved, tuple(witnesses))
