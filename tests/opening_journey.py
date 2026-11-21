"""A two-town conquest and a fresh process for each player session."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def scenario(second_treasury):
    header = struct.pack("<18i", 2, 1805, 0, 0, 2, 1, 2, 2, 0, 0, 0, 1, 10, 0, 0, 0, 0, 0)
    countries = bytearray()
    towns = bytearray()
    for seat, (tag, money) in enumerate(((b"west", 40), (b"east", second_treasury))):
        record = bytearray(180)
        struct.pack_into("<6i16s16sf", record, 0, money, 10, 20, 1, seat + 1, 2, tag, b"others", 1.0)
        countries.extend(record)
        towns.extend(struct.pack("<hhBBBBbbBb4x", seat, -1, 0, 1, 1, 1, -1, -1, 1, -1))
    return header + countries + bytes((0, 1)) + towns


def main(executable):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "global").mkdir()
        (root / "world1805-v3.btl").write_bytes(scenario(5))
        (root / "global/1805-1.btl").write_bytes(scenario(73))
        for seat in (0, 1):
            slot = root / f"slot-{seat}"
            slot.mkdir()
            for phase in ("open", "resume"):
                subprocess.run([executable, phase, str(root), str(slot), str(seat)], check=True)


if __name__ == "__main__":
    main(sys.argv[1])
