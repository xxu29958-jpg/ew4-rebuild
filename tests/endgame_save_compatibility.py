"""Compare the independent endgame evaluator with C++ battle checkpoints."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from endgame_core.combat_and_endgame import _decode_ew4save_summary
from endgame_core.settlement_witness import settlement_witness


def envelope(body, version=29):
    data = body[:8] + struct.pack("<I", version) + body[12:]
    return data + struct.pack("<I", zlib.crc32(data))


def check(root):
    fixtures = root / "cpp"
    subprocess.run([sys.argv[1], "--evaluator", fixtures], check=True)
    folder = root / "save-only"
    folder.mkdir()
    save = folder / "final.ew4save"
    for name, outcome in (("sea", None), ("win", True), ("loss", False),
                          ("landed", True), ("landed-loss", False)):
        actual = (fixtures / name).read_bytes()
        assert actual == envelope(actual[:-4]), name
        summaries = []
        for version in ((29,) if name.startswith("landed") else (28, 29)):
            save.write_bytes(actual if version == 29 else envelope(actual[:-4], version))
            summary = _decode_ew4save_summary(save)
            assert summary and summary.pop("ver") == version, (name, version)
            assert summary["round"] == 1 and summary["player_won"] is outcome
            assert summary["tot_units"] == 1 and summary["tot_str"] == 100
            summaries.append(summary)
            proof = settlement_witness(folder).metadata
            assert proof["player_won"] is outcome and not proof["conflict_reasons"]
            if outcome is None:
                assert proof["campaign_ended"] is not True and proof["winner_witness"] is None
            else:
                assert proof["campaign_ended"] is True and proof["winner_witness"] == "final.ew4save"
        assert summaries[0] == summaries[-1]

    # C++ emits identical winning states except for cost and its conditional
    # provenance byte. Locate both differences without a fixed tile offset.
    low = (fixtures / "win").read_bytes()[:-4]
    high = (fixtures / "landed").read_bytes()[:-4]
    cost = next(i for i, (a, b) in enumerate(zip(low, high)) if a != b)
    # Cost, replacements, service counters, base tile tail, disruption,
    # absent guest and durability/scars. The next tile also starts with 1.
    flag = cost + 4 + 4 + 4 + 21 + 1 + 1 + 5
    assert (low[cost], high[cost], high[flag]) == (8, 10, 1)
    no_flag = high[:flag] + high[flag + 1:]
    assert low == no_flag[:cost] + b"\x08" + no_flag[cost + 1:]
    for value in (9, 16):
        save.write_bytes(envelope(high[:cost] + bytes([value]) + high[cost + 1:]))
        assert _decode_ew4save_summary(save)["player_won"] is True
    invalid = {
        "bad CRC": high + bytes(4),
        "future": envelope(low, 30),
        "old format with extended land cost": envelope(no_flag, 28),
        "missing provenance": envelope(no_flag),
        "false provenance": envelope(high[:flag] + b"\0" + high[flag + 1:]),
        "non-boolean provenance": envelope(high[:flag] + b"\2" + high[flag + 1:]),
        "unexpected provenance": envelope(low[:flag] + b"\1" + low[flag:]),
        "isolated": envelope(high[:cost - 4] + struct.pack("<i", 1) + high[cost:]),
        # Equipment precedes the command sector and isolated-turn count.
        "equipped in city industry": envelope(high[:cost - 12] + struct.pack("<i", 1) + high[cost - 8:]),
        "equipped in city industry v28": envelope(low[:cost - 12] + struct.pack("<i", 1) + low[cost - 8:], 28),
        "over limit": envelope(high[:cost] + struct.pack("<i", 17) + high[cost + 4:]),
        "negative": envelope(low[:cost] + struct.pack("<i", -2) + low[cost + 4:]),
        "truncated": envelope(high[:flag]),
    }
    for case, data in invalid.items():
        save.write_bytes(data)
        assert _decode_ew4save_summary(save) is None, case
        proof = settlement_witness(folder).metadata
        assert proof["winner_witness"] is None and proof["player_won"] is None, case
    print("C++ V29, compatible V28, save-only outcomes and", len(invalid), "invalid inputs verified")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as scratch:
        check(Path(scratch))
