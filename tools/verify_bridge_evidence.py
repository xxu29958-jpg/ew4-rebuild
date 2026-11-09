"""Verify captured bridge grants and persistence, not whole-game qualification.

Reads only the private, isolated bridge-01 captures. No device access or writes
to saves. UI behavior is separately documented in docs/BRIDGE-QUALIFICATION.md.
HQ offsets follow the frozen x86_64 writer 0x2aaa0 and slot writer 0x52ce0.
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path

APK_HASHES = {
    "60771f4f3bcee33c200b5e23c481a81204b3e921a7e701b4e8374d48f2cb3ff1",
    "1f15042927568ace5d8d75d1e653942a60c743ddd6007f2f8db1f317d0cde4bd",
    "2b605f536e60f2f885da851d52ba69561bec9f539dd8c45dad26ebbec15ed8d2",
}
GRANTS = [
    ("01-medals-385", 735, 1, 4),
    ("02-medals-1200", 1935, 1, 4),
    ("03-medals-3600", 5535, 1, 4),
    ("04-medals-10000", 15535, 1, 4),
    ("05-badges-5", 15535, 6, 4),
    ("06-badges-10", 15535, 16, 4),
    ("07-badges-30", 15535, 46, 4),
    ("08-general-slot", 15535, 46, 5),
    ("09-restarted-hq", 15535, 46, 5),
    ("10-restarted-shop", 15535, 46, 5),
]
CONSUMED_STEPS = [
    "16-campaign-round2", "17-campaign-saved", "18-conquest-round2",
    "19-conquest-saved", "20-restarted-five-generals",
    "21-restarted-consumed-balances", "22-campaign-reloaded",
    "23-campaign-continued", "24-conquest-reloaded", "25-conquest-continued",
]
GENERAL_IDS = [118, 8, 183, 123, 130] + [-1] * 7


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_hq(data):
    require(len(data) == 4976, "Unexpected frozen HQ size")
    require(data[:8] == b"YSAE\x02\x00\x00\x00", "Wrong HQ format")
    slots = list(data[4132:4144])
    require(all(value in (0, 1) for value in slots), "Invalid unlocked flags")
    return {
        "medals": struct.unpack_from("<i", data, 20)[0],
        "badges": struct.unpack_from("<i", data, 4148)[0],
        "unlocked_slots": slots,
        "general_ids": [struct.unpack_from("<i", data, 3412 + index * 60)[0]
                        for index in range(12)],
    }


def check_hq(data, medals, badges, unlocked, generals):
    state = read_hq(data)
    require(state["medals"] == medals, "Medals do not match observed action")
    require(state["badges"] == badges, "Badges do not match observed action")
    require(state["unlocked_slots"] == [1] * unlocked + [0] * (12 - unlocked),
            "Slot grant differs")
    require(state["general_ids"] == generals, "Recruited generals differ")
    return state


def verify(root):
    installation = json.loads((root / "installation.json").read_text(encoding="utf-8"))
    require(installation["avd"] == "EW4BridgeQA_20261110", "Wrong QA environment")
    installed = {line.split()[0] for line in installation["installed_sha256"]}
    require(installed == APK_HASHES, "Wrong bridge APK baseline")
    phone = json.loads((root / "phone-readback.json").read_text(encoding="utf-8-sig"))
    require({line.split()[0] for line in phone["hashes"]} == installed,
            "Phone no longer has the qualified APKs")
    records = {}
    for capture in sorted(root.glob("*/capture.json")):
        step = capture.parent.name
        record = json.loads(capture.read_text(encoding="utf-8"))
        screen = (capture.parent / "screen.png").read_bytes()
        require(screen.startswith(b"\x89PNG\r\n\x1a\n"), f"{step}: missing PNG")
        require(digest(screen) == record["screen_sha256"], f"{step}: screenshot changed")
        for save in record["saves"]:
            data = (capture.parent / save["file"]).read_bytes()
            require(len(data) == save["bytes"] and digest(data) == save["sha256"],
                    f"{step}: {save['file']} changed")
        records[step] = record

    states = {}
    for step, medals, badges, unlocked in GRANTS:
        require(step in records, f"Missing grant observation: {step}")
        states[step] = check_hq((root / step / "headquarter.sav").read_bytes(),
                               medals, badges, unlocked, [-1] * 12)
    for step in CONSUMED_STEPS:
        require(step in records, f"Missing consumer observation: {step}")
        states[step] = check_hq((root / step / "headquarter.sav").read_bytes(),
                               13540, 38, 5, GENERAL_IDS)

    for number, before_step, after_step in [
        (1, "08-general-slot", "09-restarted-hq"),
        (2, "19-conquest-saved", "20-restarted-five-generals"),
    ]:
        restart = json.loads((root / f"restart-{number:02}.json").read_text(encoding="utf-8-sig"))
        require(restart["stopped"] is True, "Process termination not recorded")
        require(str(restart["before_pid"]) == records[before_step]["pid"], "Wrong previous process")
        require(records[before_step]["pid"] != records[after_step]["pid"], "Process did not change")
        require((root / before_step / "headquarter.sav").read_bytes()
                == (root / after_step / "headquarter.sav").read_bytes(), "HQ changed across restart")

    for filename, mode, saved, loaded in [
        ("game1.sav", 1, "17-campaign-saved", "22-campaign-reloaded"),
        ("conquest1.sav", 2, "19-conquest-saved", "24-conquest-reloaded"),
    ]:
        data = (root / saved / filename).read_bytes()
        require(len(data) >= 104 and data[:8] == b"YSAE\x01\x00\x00\x00", "Wrong battle save format")
        require(struct.unpack_from("<I", data, 8)[0] == mode, "Wrong mode")
        require(data[12:16] == b"fra\x00" and struct.unpack_from("<I", data, 68)[0] == 2,
                "Wrong saved country or round")
        require(data == (root / loaded / filename).read_bytes(), "Battle file changed before load")

    files = [{"path": str(path.relative_to(root)).replace("\\", "/"),
              "bytes": path.stat().st_size, "sha256": digest(path.read_bytes())}
             for path in sorted(root.rglob("*")) if path.is_file()]
    return {"schema": "ew4-bridge-evidence/v1", "scope": "Frozen bridge grants and sampled persistence; no independent game qualification",
            "apk_sha256": sorted(installed), "captured_steps": len(records),
            "verified_hq_states": states, "verified_restarts": 2,
            "verified_saved_modes": ["campaign", "conquest"], "files": files}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture_root", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    receipt = verify(args.capture_root)
    args.output.write_text(json.dumps(receipt, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Verified {len(receipt['verified_hq_states'])} HQ states, two restarts and two mode saves")
