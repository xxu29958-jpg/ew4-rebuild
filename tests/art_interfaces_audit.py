"""Automated audit for V2.5 six standardized art interfaces, bounds, 32-nation data, and tier locks (A01/A02/A04/A07/A13)."""
import argparse
import json
import math
from pathlib import Path
import re
import struct
import sys
import unittest

REPO = Path(__file__).resolve().parents[1]
INTERFACES_DIR = REPO / "artwork" / "interfaces"

REQUIRED_INTERFACES = (
    "terrain_surface.json",
    "settlement_architecture.json",
    "fortification_trench.json",
    "unit_formation.json",
    "universal_decals.json",
    "nation_visuals.json",
)

EXPECTED_CULTURES = {
    "western_europe",
    "central_europe",
    "eastern_europe",
    "mediterranean_ottoman",
    "nordic",
    "east_asia",
    "south_southeast_asia",
}

EXPECTED_NATIONS = [
    "fra", "gbr", "aus", "spa", "rus", "ned", "pru", "tur",
    "usa", "por", "swe", "chi", "mhr", "koi", "bav", "den",
    "nap", "che", "per", "mar", "jap", "kor", "sia", "sax",
    "pie", "egy", "alg", "sik", "vnm", "pap", "bur", "hai",
]


def png_dimensions(path: Path) -> tuple[int, int]:
    header = path.read_bytes()[:24]
    if len(header) < 24 or header[:8] != b"\x89PNG\r\n\x1a\n" or header[12:16] != b"IHDR":
        raise ValueError(f"Invalid PNG header in {path}")
    return struct.unpack(">II", header[16:24])


def load_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


class ArtInterfacesAuditTest(unittest.TestCase):
    STAGED_ASSETS: Path | None = None

    def test_a01_six_standardized_interfaces_present_and_loaded(self):
        for filename in REQUIRED_INTERFACES:
            p = INTERFACES_DIR / filename
            self.assertTrue(p.is_file(), f"Missing art interface file: {p}")
            data = load_json(p)
            self.assertEqual(data.get("schema_version"), "2.5", filename)
        loader = (REPO / "android" / "java" / "org" / "ew4" / "rebuild" / "ArtInterfaces.java").read_text(encoding="utf-8")
        self.assertIn("visual/art-interfaces.json", loader)
        compiler = (REPO / "tools" / "compile_art_interfaces.py").read_text(encoding="utf-8")
        for filename in REQUIRED_INTERFACES:
            self.assertIn(filename, compiler)

    def test_a02_architecture_bounds_vegetation_exclusion_and_shadows(self):
        terrain = load_json(INTERFACES_DIR / "terrain_surface.json")
        settlement = load_json(INTERFACES_DIR / "settlement_architecture.json")
        proj = terrain["projection"]
        self.assertEqual(proj["hex_width_px"], 64)
        self.assertEqual(proj["row_step_px"], 54)
        self.assertLessEqual(abs(proj["oblique_tilt_deg"] - 38), 5)
        self.assertEqual(proj["light_azimuth_deg"], 315)
        self.assertGreaterEqual(terrain["vegetation_exclusion"]["settlement_radius_px"], 28)

        m = settlement["metrics"]
        self.assertLessEqual(m["max_body_width_px"], 48)
        self.assertLessEqual(m["max_body_height_px"], 40)
        self.assertLessEqual(m["max_incircle_ratio"], 0.75)
        self.assertLessEqual(m["max_pier_reach_px"], 19)
        self.assertLessEqual(m["max_pier_sea_ratio"], 0.30)
        self.assertGreaterEqual(m["contact_shadow_alpha"], round(255 * 0.30))
        self.assertLessEqual(m["contact_shadow_alpha"], round(255 * 0.45))
        self.assertEqual(m["contact_shadow_offset_px"], [3.0, 4.5])

        board_surface = (REPO / "tools" / "board_surface.py").read_text(encoding="utf-8")
        self.assertIn("excluded_centers=excluded_centers", board_surface)
        self.assertIn("nx_m =", board_surface)
        board_landforms = (REPO / "tools" / "board_landforms.py").read_text(encoding="utf-8")
        self.assertIn("exclusion_radius=28.0", board_landforms)

    def test_a04_unit_scale_perspective_and_grounding_contract(self):
        units = load_json(INTERFACES_DIR / "unit_formation.json")
        sr = units["scale_rules"]
        self.assertGreaterEqual(sr["target_height_min_px"], round(64 * 0.45))
        self.assertLessEqual(sr["target_height_max_px"], round(64 * 0.60) + 1)
        self.assertEqual(sr["shadow_offset_px"], [3.0, 4.5])
        for cat in ("infantry", "cavalry", "artillery", "navy"):
            h = units["categories"][cat]["target_height_px"]
            self.assertGreaterEqual(h, 29.0)
            self.assertLessEqual(h, 38.0)

    def test_a07_32_nations_and_7_culture_circles_data_driven(self):
        nations = load_json(INTERFACES_DIR / "nation_visuals.json")
        settlement = load_json(INTERFACES_DIR / "settlement_architecture.json")
        circles = set(settlement["culture_circles"].keys())
        self.assertEqual(circles, EXPECTED_CULTURES)
        self.assertEqual(nations["nation_count"], 32)
        entries = nations["nations"]
        self.assertEqual(len(entries), 32)
        seen_ids = set()
        for idx, tag in enumerate(EXPECTED_NATIONS):
            self.assertIn(tag, entries)
            item = entries[tag]
            self.assertEqual(item["id"], idx)
            seen_ids.add(item["id"])
            self.assertIn(item["culture_circle"], EXPECTED_CULTURES)
            for cfield in ("territory_color", "original_color", "primary_color", "secondary_color"):
                self.assertRegex(item[cfield], r"^#[0-9A-Fa-f]{6}$")
        self.assertEqual(seen_ids, set(range(32)))

    def test_a13_anti_explosion_state_tier_locks(self):
        settlement = load_json(INTERFACES_DIR / "settlement_architecture.json")
        trench = load_json(INTERFACES_DIR / "fortification_trench.json")
        units = load_json(INTERFACES_DIR / "unit_formation.json")
        decals = load_json(INTERFACES_DIR / "universal_decals.json")
        self.assertEqual(set(settlement["prosperity_tiers"].keys()), {"0", "1", "2"})
        self.assertEqual(set(settlement["durability_tiers"].keys()), {"0", "1", "2"})
        self.assertEqual(set(trench["durability_tiers"].keys()), {"0", "1", "2"})
        self.assertEqual(len(units["tiers"]), 4)
        self.assertEqual(len(trench["bitmask_directions"]), 6)
        self.assertGreaterEqual(len(decals["cells"]), 10)

    def test_optional_staged_assets_and_shore_anchors(self):
        assets = self.STAGED_ASSETS
        if assets is None:
            return
        visual = assets / "visual"
        self.assertTrue((visual / "art-interfaces.json").is_file())
        decoded_bytes = 0
        for png_name in ("v25-decals.png", "v25-trenches.png", "v25-settlement-tiers.png"):
            p = visual / png_name
            self.assertTrue(p.is_file(), f"Missing compiled atlas {p}")
            w, h = png_dimensions(p)
            decoded_bytes += w * h * 4
        self.assertLess(decoded_bytes, 20 * 1024 * 1024, "Compiled V2.5 atlases exceed 20MB budget")

        anchors_path = assets / "theater" / "relief" / "structure-anchors.json"
        self.assertTrue(anchors_path.is_file(), f"Missing {anchors_path}")
        anchors = load_json(anchors_path)
        norm_count = 0
        for tile_id, vals in anchors.items():
            self.assertEqual(len(vals), 4, f"Anchor {tile_id} missing shore normal tuple")
            nx, ny = vals[2] / 1000.0, vals[3] / 1000.0
            mag = math.hypot(nx, ny)
            if mag > 0:
                self.assertAlmostEqual(mag, 1.0, delta=0.05)
                norm_count += 1
        self.assertGreater(norm_count, 20)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--assets", type=Path, default=None)
    args, remaining = parser.parse_known_args()
    ArtInterfacesAuditTest.STAGED_ASSETS = args.assets
    unittest.main(argv=[sys.argv[0], *remaining])
