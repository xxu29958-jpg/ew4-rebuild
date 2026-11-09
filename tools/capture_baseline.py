"""Read-only acquisition of an installed Android reference; never starts the app."""
from __future__ import annotations

import argparse
import hashlib
import json
import stat
import subprocess
import zipfile
from collections import Counter
from datetime import datetime, timezone
from pathlib import Path


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", required=True, type=Path)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--package", default="com.easytech.ew4")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    (output / "apks").mkdir()
    (output / "metadata").mkdir()
    audit: list[dict] = []

    def adb(*parts: str, required: bool = True) -> subprocess.CompletedProcess:
        command = [str(args.adb), "-s", args.serial, *parts]
        result = subprocess.run(command, capture_output=True, timeout=120)
        record = {
            "arguments": list(parts), "exit_code": result.returncode,
            "stdout": result.stdout.decode("utf-8", errors="replace"),
            "stderr": result.stderr.decode("utf-8", errors="replace"),
        }
        audit.append(record)
        (output / "metadata" / "commands.json").write_text(
            json.dumps(audit, ensure_ascii=False, indent=2), encoding="utf-8")
        if required and result.returncode:
            raise RuntimeError(f"Command failed: {parts}: {record['stderr']}")
        return result

    metadata = {"captured_at_utc": datetime.now(timezone.utc).isoformat(),
                "package": args.package, "serial": args.serial,
                "provenance": "Owner-provided installed package; publisher authenticity not yet verified"}
    properties = ["ro.product.model", "ro.product.device", "ro.build.version.release",
                  "ro.build.version.sdk", "ro.product.cpu.abilist", "ro.build.fingerprint"]
    metadata["device"] = {
        prop: adb("shell", "getprop", prop).stdout.decode().strip() for prop in properties}
    package_dump = adb("shell", "dumpsys", "package", args.package).stdout.decode("utf-8")
    (output / "metadata" / "package.txt").write_text(package_dump, encoding="utf-8")
    paths = adb("shell", "pm", "path", args.package).stdout.decode().splitlines()
    apk_paths = [line.removeprefix("package:").strip() for line in paths if line.startswith("package:")]
    if not apk_paths or len({Path(p).name for p in apk_paths}) != len(apk_paths):
        raise RuntimeError("Missing APKs or colliding filenames; refuse ambiguous capture")
    artifacts = []
    all_entries = []
    for remote in apk_paths:
        local = output / "apks" / Path(remote).name
        before = adb("shell", "sha256sum", remote).stdout.decode().split()[0]
        adb("pull", remote, str(local))
        local_hash = sha256(local)
        after = adb("shell", "sha256sum", remote).stdout.decode().split()[0]
        if before != local_hash or after != local_hash:
            raise RuntimeError(f"Source changed or copy mismatch: {remote}")
        with zipfile.ZipFile(local) as archive:
            corrupt = archive.testzip()
            if corrupt:
                raise RuntimeError(f"Corrupt ZIP member: {corrupt}")
            entries = [{"apk": local.name, "name": item.filename,
                        "size": item.file_size, "compressed_size": item.compress_size,
                        "crc32": f"{item.CRC:08x}"} for item in archive.infolist()]
        all_entries.extend(entries)
        artifacts.append({"file": f"apks/{local.name}", "remote": remote,
                          "size": local.stat().st_size, "sha256": local_hash,
                          "remote_hash_before_and_after_match": True, "zip_crc_pass": True})
        local.chmod(stat.S_IREAD)
    metadata["artifacts"] = artifacts
    metadata["save_access_probe"] = adb("shell", "run-as", args.package, "id", required=False).returncode
    metadata["external_paths_probe"] = adb(
        "shell", "ls", "-la", f"/sdcard/Android/data/{args.package}",
        f"/sdcard/Android/obb/{args.package}", required=False).returncode
    if metadata["save_access_probe"] == 0:
        metadata["player_save_backup"] = "NOT_ACQUIRED: run-as is available but this tool does not acquire private saves"
    else:
        metadata["player_save_backup"] = "NOT_ACQUIRED: private data inaccessible through run-as; do not replace original"
    metadata["app_started_or_modified"] = False
    (output / "manifest.json").write_text(json.dumps(metadata, ensure_ascii=False, indent=2), encoding="utf-8")
    (output / "inventory.json").write_text(json.dumps(all_entries, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({"output": str(output), "artifacts": artifacts,
                      "entries": len(all_entries),
                      "extensions": Counter(Path(e["name"]).suffix for e in all_entries),
                      "save_backup": metadata["player_save_backup"]}, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
