"""France 1823, one complete round against the archived 2a4c919 observer."""
from hashlib import sha256
from pathlib import Path
from tempfile import mkdtemp
import json
import zlib
import os
import shutil
import subprocess
import sys

# Generated independently by the Stage 2 frozen observer, SHA-256 a54b88fb...94eb6a.
GOLD = {
    "initial.ew4save": "982800e25d5f54295c34de9977cba338fde99e351ddbd9a3483d5edf468ff52a",
    "final.ew4save": "be522a9de90e8d72a2bbe15588464584ff01c7d110b70cea0ce416dd2813c7d6",
    "commands.tsv": "306380ce75106db599d5fae9b182a1977a8503e6b1d8ab406bcdf4b12281e757",
    "rng.tsv": "ed23437849bb18001d0a723a7e63a612771cd47e397602cde55f8559a627ded1",
    "unit-actions.tsv": "bb4fb74731a84fef299cef41f1a320b5be1922df09b9fe8b9732ae7f4ed89ca1",
}
def dig(p):
    return sha256(p.read_bytes()).hexdigest()

def check_recording(p, expected):
    data = p.read_bytes()
    if p.suffix == ".ew4save" and data[8:12] == (29).to_bytes(4, "little"):
        # Frozen v28 has no landed sea-range costs. Compare every payload
        # byte against that archive, including the original generation.
        assert zlib.crc32(data[:-4]) == int.from_bytes(data[-4:], "little")
        prior = data[:8] + (28).to_bytes(4, "little") + data[12:-4]
        data = prior + zlib.crc32(prior).to_bytes(4, "little")
    assert sha256(data).hexdigest() == expected, p.name

def main():
    exe, assets, rec, build = map(Path, sys.argv[1:])
    folder = Path(mkdtemp(prefix="operators-off-", dir=build))
    inp = folder/"input"
    inp.mkdir()
    shutil.copyfile(rec/"initial.ew4save", inp/"initial.ew4save")
    head, row = (rec/"experiment.tsv").read_text().splitlines()
    cols = row.split("\t")
    assert cols[:5] == ["world1805-theater.btl","0","1823","enhanced","enhanced"]
    reference = os.environ.get("EW4_V35_FROZEN_REFERENCE")
    if reference:
        assert dig(Path(reference)) == "a54b88fbca39560a713aef742660db57c181805f42599cac7afe81febb94eb6a"
        frozen = folder/"frozen"
        subprocess.run([reference, "observe", str(assets), *cols[:5], "steady", "domination", "1", str(frozen), "standard"],
                       check=True)
        for name, expected in GOLD.items():
            assert dig(frozen/name) == expected, name
    for arm in ("standard", "seat-v35-operators=0:00"):
        cols[7], cols[9] = "1", arm
        (inp/"experiment.tsv").write_text(head+"\n"+"\t".join(cols)+"\n")
        dest = folder/("implicit" if arm=="standard" else "explicit")
        args = [str(exe),"stage0b-replay",str(assets),str(inp)]
        subprocess.run([*args,str(dest),"--checkpoints"], check=True)
        for name, expected in GOLD.items():
            check_recording(dest/name, expected)
        assert len((dest/"rng.tsv").read_bytes().splitlines())==545
        checkpoint=dest/"submitted"
        suffix=folder/(dest.name+"-cold")
        subprocess.run([*args,str(suffix),"--resume-from",str(checkpoint)], check=True)
        check_recording(suffix/"final.ew4save", GOLD["final.ew4save"])
        step = int((checkpoint/"duel.tsv").read_text().splitlines()[0].split()[1])
        for name in ("commands.tsv", "unit-actions.tsv", "rng.tsv"):
            original = (dest/name).read_bytes().splitlines(keepends=True)
            tail = (suffix/name).read_bytes()
            if name == "rng.tsv":
                expected = original[0] + b"".join(original[step+1:])
            else:
                expected = original[0] + b"".join(r for r in original[1:] if int(r.split(b"\t",1)[0]) > step)
            assert tail == expected, (name, step)
    for u in ("0", "1"):
        base = "seat-v35-operators=0:0" + u
        weighted_zero = "seat-v35-operators=0:1" + u + ";seat-v35-zero-weight=0"
        hashes = []
        for index, arm in enumerate((base, weighted_zero)):
            cols[7], cols[9] = "1", arm
            (inp/"experiment.tsv").write_text(head+"\n"+"\t".join(cols)+"\n")
            dest = folder/f"zero-lambda-u{u}-{index}"
            subprocess.run([*args, str(dest)], check=True)
            hashes.append({name: dig(dest/name) for name in GOLD})
        assert hashes[0] == hashes[1], (u, hashes)
    (folder/"receipt.json").write_text(json.dumps(dict(ticks=543, hashes=GOLD, frozen_reference=reference,
                                                          zero_lambda_u0_u1=True),indent=2))
    print(folder)

if __name__=="__main__":
    main()
