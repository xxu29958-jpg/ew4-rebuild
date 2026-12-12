"""Exercise each current cutpoint in an independent OS process and retain its raw bytes."""
from hashlib import sha256
from pathlib import Path
from tempfile import mkdtemp
import json
import subprocess
import sys
import zlib


def frozen_digest(path):
    # These fixtures never land a formation with an extended sea cost.
    # Check the current envelope and the original v28 payload separately.
    data = path.read_bytes()
    assert int.from_bytes(data[8:12], "little") == 29
    assert zlib.crc32(data[:-4]) == int.from_bytes(data[-4:], "little")
    prior = data[:8] + (28).to_bytes(4, "little") + data[12:-4]
    return sha256(prior + zlib.crc32(prior).to_bytes(4, "little")).hexdigest()


def main():
    executable, build = map(Path, sys.argv[1:])
    root = Path(mkdtemp(prefix="surge-matched-", dir=build))
    subprocess.run([executable, "surge_post_settlement_matched_pair", root], check=True)
    pinned = {
        "root-infantry": "a9220bfcc71774f0a6a74980d23851ce77604dd0438ed969ae8acf58b4051ba4",
        "root-cavalry": "6fb41a721c4189a919da7e80a606d7b467d523a6103aac77a013c726ad736716",
        "infantry": "574b41074c3a01ef68a942014e16b20e610acfda8edb997be44f6229f1fc8838",
        "cavalry": "fe4e8799912fde6fd6c4a38fdb815aa158d344b6622a69f69c553060a48b2b5f",
    }
    for role in ("infantry", "cavalry"):
        assert frozen_digest(root / f"root-{role}.ew4save") == pinned["root-" + role]
        for mode in ("instant", "queued"):
            assert frozen_digest(root / f"{role}-{mode}-pending.ew4save") == pinned[role]
    receipts = {}
    for attack in sorted(root.glob("*-attack.ew4save")):
        label = attack.name.removesuffix("-attack.ew4save")
        output = subprocess.check_output([executable, "--resume", root, label], text=True).strip()
        print(output)
        receipts[label] = {
            "cold_resume": output,
            "cut_sha256": sha256(attack.read_bytes()).hexdigest(),
            "terminal_sha256": sha256((root / (label + "-terminal.ew4save")).read_bytes()).hexdigest(),
        }
    assert len(receipts) == 8
    (root / "receipt.json").write_text(json.dumps(receipts, indent=2))
    print(root)


if __name__ == "__main__":
    main()
