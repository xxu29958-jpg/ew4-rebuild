"""Read finite measurements and exact identities before any fit or split."""
from __future__ import annotations

import csv
import io
import math
import re


def integer(value: str) -> int:
    """Accept exact integer spellings, never truncate a label or round a group ID."""
    if not re.fullmatch(r"[+-]?[0-9]+(?:\.0+)?", value):
        raise ValueError("expected an integer")
    return int(value.partition(".")[0])


def finite(value: str) -> float:
    x = float(value)
    if not math.isfinite(x):
        raise ValueError("expected a finite measurement")
    return x


def observations(data: bytes, *layouts, key, integers=(), measurements=()):
    """Yield typed records in the original order. Identity is checked after conversion.

    The adapter supplies complete ordered layouts, independent observation keys
    and the fields to convert. Other fields are nonempty text. No implicit imputation.
    """
    reader = csv.reader(io.StringIO(data.decode("utf8"), newline=""), delimiter="\t", strict=True)
    try:
        fields = tuple(next(reader, ()))
        if not fields or fields not in layouts or len(set(fields)) != len(fields):
            raise ValueError("missing, duplicate or out-of-order fields")
        if (not key or not set(key) <= set(fields) or set(integers) & set(measurements)
                or (set(integers) | set(measurements)) - set().union(*layouts)):
            raise ValueError("invalid observation contract")
        parse = {name: integer for name in integers}
        parse.update({name: finite for name in measurements})
        decoders = tuple(parse.get(name, str) for name in fields)
        seen = set()
        for values in reader:
            try:
                if len(values) != len(fields) or any(not x.strip() or "\0" in x for x in values):
                    raise ValueError("missing or extra observation field")
                record = {name: fn(x) for name, fn, x in zip(fields, decoders, values)}
                identity = tuple(record[name] for name in key)
                if identity in seen:
                    raise ValueError("duplicate observation")
                seen.add(identity)
            except ValueError as error:
                raise ValueError(f"line {reader.line_num}: {error}") from error
            yield record
        if not seen:
            raise ValueError("empty observation table")
    except csv.Error as error:
        raise ValueError(f"malformed table near line {reader.line_num}") from error
