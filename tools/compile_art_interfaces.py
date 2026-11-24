"""Compile the 6 V2.5 standardized art interfaces and vector atlases."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
from generate_v25_plates import generate_all

REPO = Path(__file__).resolve().parents[1]
INTERFACES_DIR = REPO / "artwork" / "interfaces"

INTERFACE_NAMES = (
    "terrain_surface.json",
    "settlement_architecture.json",
    "fortification_trench.json",
    "unit_formation.json",
    "universal_decals.json",
    "nation_visuals.json",
)


def _validate_interfaces(specs: dict[str, dict]) -> None:
    sa = specs["settlement_architecture"]
    metrics = sa["metrics"]
    if metrics["max_body_width_px"] > 48 or metrics["max_body_height_px"] > 40:
        raise ValueError("Settlement building cap exceeds 48x40px")
    if metrics["max_pier_reach_px"] > 19:
        raise ValueError("Harbor pier reach exceeds 19px")
    if set(sa["prosperity_tiers"].keys()) != {"0", "1", "2"}:
        raise ValueError("Prosperity tiers must be locked to 3 levels (0..2)")
    if set(sa["durability_tiers"].keys()) != {"0", "1", "2"}:
        raise ValueError("Settlement durability tiers must be locked to 3 levels (0..2)")

    nv = specs["nation_visuals"]
    nations = nv["nations"]
    if len(nations) != 32:
        raise ValueError(f"Expected 32 playable nations, got {len(nations)}")
    seen_ids = set()
    circles = set(sa["culture_circles"].keys())
    for tag, entry in nations.items():
        if entry["id"] in seen_ids:
            raise ValueError(f"Duplicate nation id {entry['id']}")
        seen_ids.add(entry["id"])
        if entry["culture_circle"] not in circles:
            raise ValueError(f"Nation {tag} has unknown culture circle {entry['culture_circle']}")

    ft = specs["fortification_trench"]
    dirs = ft["bitmask_directions"]
    if [d["bit"] for d in dirs] != [0, 1, 2, 3, 4, 5]:
        raise ValueError("Trench bitmask must cover exact 6 bits 0..5")
    if set(ft["durability_tiers"].keys()) != {"0", "1", "2"}:
        raise ValueError("Trench durability tiers must be locked to 3 levels (0..2)")

    uf = specs["unit_formation"]
    sr = uf["scale_rules"]
    for cat, cfg in uf["categories"].items():
        h = cfg["target_height_px"]
        if not (sr["target_height_min_px"] <= h <= sr["target_height_max_px"]):
            raise ValueError(f"Unit category {cat} height {h} outside 29..38px")
    if len(uf["tiers"]) != 4:
        raise ValueError("Unit formation must lock to 4 tiers")


def compile_interfaces(target_dir: Path) -> dict[str, str]:
    target_dir.mkdir(parents=True, exist_ok=True)
    specs = {}
    inputs = {}
    for fname in INTERFACE_NAMES:
        path = INTERFACES_DIR / fname
        raw = path.read_bytes()
        inputs["project/artwork/interfaces/" + fname] = hashlib.sha256(raw).hexdigest()
        specs[fname.removesuffix(".json")] = json.loads(raw.decode("utf-8"))

    _validate_interfaces(specs)

    gen_script = REPO / "tools" / "generate_v25_plates.py"
    inputs["project/tools/generate_v25_plates.py"] = hashlib.sha256(gen_script.read_bytes()).hexdigest()
    sizes = generate_all(target_dir)
    total_decoded_bytes = sum(w * h * 4 for w, h in sizes.values())

    total_mb = total_decoded_bytes / (1024 * 1024)
    if total_mb >= 20.0:
        raise ValueError(f"V2.5 atlases decoded size {total_mb:.2f}MB exceeds 20MB budget")

    merged = {
        "schema_version": "2.5",
        "decoded_atlas_mb": round(total_mb, 3),
        **specs,
    }
    (target_dir / "art-interfaces.json").write_text(
        json.dumps(merged, ensure_ascii=False, separators=(",", ":")),
        encoding="utf-8",
    )
    return inputs


if __name__ == "__main__":
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)
        hashes = compile_interfaces(out)
        for p in sorted(out.iterdir()):
            print(p.name, p.stat().st_size, "bytes")
        print("Validated", len(hashes), "interface inputs cleanly.")
