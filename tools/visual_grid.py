"""Row-major presentation cells. These files are never used by the rule engine."""
from struct import Struct
from zlib import crc32

FIELDS = 10
HEADER = Struct(">4sii")
MAGIC = b"VGR1"


def filename(map_id):
    if type(map_id) is not int or not 0 < map_id < 2**31:
        raise ValueError("bad visual map id")
    return f"grid-{map_id}.bin"


def _count(size):
    if type(size) is not int or not 0 < size <= (2**31 - 1) // FIELDS:
        raise ValueError("invalid visual cell count")
    return size


def _payload(rows):
    _count(len(rows))
    data = bytearray()
    for row in rows:
        if len(row) != FIELDS or any(type(v) is not int or not 0 <= v <= 255 for v in row):
            raise ValueError("visual cell must contain ten unsigned bytes")
        data.extend(row)
    return data


def pack_maps(records):
    """Produce new descriptors and sidecars without changing any input rows."""
    descriptors = {}
    files = {}
    for key, record in records.items():
        entry = record.copy()
        name = filename(entry["id"])
        if name in files or "cellTable" in entry or "cells" not in entry:
            raise ValueError("ambiguous visual cell table")
        rows = entry.pop("cells")
        data = _payload(rows)
        entry["cellTable"] = {"count": len(rows), "crc32": crc32(data)}
        files[name] = HEADER.pack(MAGIC, entry["id"], len(rows)) + data
        descriptors[key] = entry
    return descriptors, files


def unpack_map(entry, read):
    """Verify identity, exact length and bytes. Also inspect legacy inline packs."""
    name = filename(entry["id"])
    if "cells" in entry:
        if "cellTable" in entry:
            raise ValueError("ambiguous visual cell table")
        return bytes(_payload(entry["cells"]))
    table = entry["cellTable"]
    count = _count(table["count"])
    raw = read(name)
    if len(raw) != HEADER.size + FIELDS * count or HEADER.unpack_from(raw) != (MAGIC, entry["id"], count):
        raise ValueError(f"wrong visual cell table for {name}")
    payload = raw[HEADER.size:]
    if type(table["crc32"]) is not int or crc32(payload) != table["crc32"]:
        raise ValueError(f"wrong visual cell checksum for {name}")
    return payload
