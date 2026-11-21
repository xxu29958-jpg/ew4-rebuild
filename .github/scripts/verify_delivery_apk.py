"""Read the packaged 1805 scenarios for the C++ qualification suite."""
import argparse
from pathlib import Path
from zipfile import ZipFile


def extract_openings(apk, destination):
    libraries = {f"lib/{abi}/libew4_android.so" for abi in ("arm64-v8a", "x86_64")}
    inputs = ["content-id.txt", "global/command-centers.txt", "combat-catalog.txt", "world1805-v3.btl", "global/world1805.bin",
              "global/opening.json", "global/settlements.json",
              *(f"global/1805-{seat}.btl" for seat in range(1, 32))]
    with ZipFile(apk) as archive:
        names = archive.namelist()
        if len(names) != len(set(names)):
            raise ValueError("Duplicate APK entry")
        if {name for name in names if name.endswith(".so")} != libraries or "classes.dex" not in names:
            raise ValueError("Missing Android entry point or unexpected native library set")
        if any(name.startswith("assets/") and name.endswith((".dex", ".jar")) for name in names):
            raise ValueError("Unexpected executable in packaged data")
        classic = set(archive.read("assets/scenario-files.txt").decode("utf-8").splitlines())
        if len(classic) != 101 or not all("assets/" + name in names for name in classic):
            raise ValueError("Expected the 101 packaged classic scenarios")
        destination.mkdir()
        for name in inputs:
            path = destination / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(archive.read("assets/" + name))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    extract_openings(args.apk, args.destination)
