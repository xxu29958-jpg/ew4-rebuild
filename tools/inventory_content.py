"""Inventory reference APK bytes without treating metadata as runtime reachability."""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import xml.etree.ElementTree as ET
import zipfile
from collections import Counter
from pathlib import Path


def inventory(apk: Path) -> dict:
    result = {"apk_sha256": hashlib.sha256(apk.read_bytes()).hexdigest(),
              "evidence_kind": "static_package_data", "runtime_reachability": "not_established"}
    with zipfile.ZipFile(apk) as archive:
        names = set(archive.namelist())
        tables = []
        for name in sorted(names):
            if not re.fullmatch(r"assets/def_[^/]+\.xml", name):
                continue
            data = archive.read(name)
            root = ET.fromstring(data)
            references = []
            for entry in root.iter():
                if "file" in entry.attrib:
                    target = entry.attrib["file"]
                    references.append({"record": entry.get("name"), "file": target,
                                       "exists_at_assets_root": f"assets/{target}" in names})
            tables.append({"file": name, "sha256": hashlib.sha256(data).hexdigest(),
                           "elements": dict(Counter(entry.tag for entry in root.iter())),
                           "file_references": references})
        result["definition_tables"] = tables
        btl_records = []
        for name in sorted(n for n in names if n.startswith("assets/") and n.endswith(".btl")):
            data = archive.read(name)
            category = re.match(r"assets/([a-z]+)", name).group(1)
            btl_records.append({"file": name, "category": category, "bytes": len(data),
                                "sha256": hashlib.sha256(data).hexdigest(),
                                "prefix_16_hex": data[:16].hex()})
        result["battle_files"] = btl_records
        result["battle_file_counts"] = dict(Counter(row["category"] for row in btl_records))
        result["native_libraries"] = [
            {"file": name, "bytes": len(archive.read(name)),
             "sha256": hashlib.sha256(archive.read(name)).hexdigest()}
            for name in sorted(names) if name.startswith("lib/") and name.endswith(".so")]
    return result


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = inventory(args.apk)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("x", encoding="utf-8") as output:
        json.dump(data, output, ensure_ascii=False, indent=2)
    missing = sum(not r["exists_at_assets_root"] for t in data["definition_tables"]
                  for r in t["file_references"])
    print(json.dumps({"output": str(args.output), "battle_file_counts": data["battle_file_counts"],
                      "definition_tables": len(data["definition_tables"]),
                      "missing_static_references": missing}, ensure_ascii=False))


if __name__ == "__main__":
    main()
