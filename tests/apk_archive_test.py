import os
from pathlib import Path
import sys
import tempfile
import unittest
import warnings
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from apk_archive import assemble_apk, native_inputs


class ApkArchiveTests(unittest.TestCase):
    def test_identical_payloads_ignore_order_permissions_comments_and_mtime(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            payloads = {"AndroidManifest.xml": b"binary-manifest", "assets/visual/music.mp3": b"audio" * 50}
            outputs = []
            for index in range(2):
                source = root / (str(index) + ".apk")
                with zipfile.ZipFile(source, "w") as archive:
                    archive.comment = str(index).encode()
                    for name in sorted(payloads, reverse=bool(index)):
                        entry = zipfile.ZipInfo(name, (2000 + index, 1, 1, 0, 0, 0))
                        entry.external_attr = (0o100600 + index) << 16
                        entry.comment = b"irrelevant input comment"
                        entry.compress_type = zipfile.ZIP_STORED if name.endswith("mp3") else zipfile.ZIP_DEFLATED
                        archive.writestr(entry, payloads[name])
                dex = root / (str(index) + ".dex")
                dex.write_bytes(b"compiled-dex")
                so_file = root / (str(index) + ".so")
                so_file.write_bytes(b"\x7fELF" + b"\x00" * 64)
                os.utime(dex, (1000000000 + index * 100, 1000000000 + index * 100))
                os.utime(so_file, (1000000000 + index * 100, 1000000000 + index * 100))
                output = root / ("output-" + str(index) + ".apk")
                assemble_apk(source, output, [(dex, "classes.dex"), (so_file, "lib/arm64-v8a/libew4_android.so")])
                outputs.append(output.read_bytes())
                with zipfile.ZipFile(output) as archive:
                    self.assertEqual(
                        archive.namelist(), sorted([*payloads, "classes.dex", "lib/arm64-v8a/libew4_android.so"])
                    )
                    self.assertEqual(archive.read("classes.dex"), b"compiled-dex")
                    self.assertEqual(
                        archive.getinfo("lib/arm64-v8a/libew4_android.so").compress_type, zipfile.ZIP_STORED
                    )
                    for name, data in payloads.items():
                        self.assertEqual(archive.read(name), data)
                    self.assertEqual(archive.getinfo("assets/visual/music.mp3").compress_type, zipfile.ZIP_STORED)
                    self.assertIsNone(archive.testzip())
            self.assertEqual(outputs[0], outputs[1])

    def test_duplicate_entries_fail_before_output_is_created(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root / "base.apk", root / "out.apk"
            with warnings.catch_warnings():
                warnings.simplefilter("ignore", UserWarning)
                with zipfile.ZipFile(source, "w") as archive:
                    archive.writestr("classes.dex", b"first")
                    archive.writestr("classes.dex", b"second")
            with self.assertRaisesRegex(ValueError, "Duplicate APK entry"):
                assemble_apk(source, output, [])
            self.assertFalse(output.exists())
            with zipfile.ZipFile(source, "w") as archive:
                archive.writestr("classes.dex", b"resource")
            dex = root / "classes.dex"
            dex.write_bytes(b"compiled")
            with self.assertRaisesRegex(ValueError, "Duplicate APK entry"):
                assemble_apk(source, output, [(dex, "classes.dex")])
            self.assertFalse(output.exists())

    def test_existing_destination_is_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "existing.apk"
            output.write_bytes(b"protected")
            with self.assertRaises(FileExistsError):
                assemble_apk(Path(directory) / "unused.apk", output, [])
            self.assertEqual(output.read_bytes(), b"protected")

    def test_native_receipt_includes_compiled_model(self):
        root = Path(__file__).resolve().parents[1]
        files = native_inputs(root)
        self.assertEqual(len(files), len(set(files)))
        self.assertTrue(all(p.is_file() for p in files))
        self.assertIn(root / "src/rules/calibrated_combat_weights.inl", files)
        self.assertIn(root / "src/rules/calibrated_combat_model.cpp", files)
        self.assertIn(root / "src/algorithms/bayesian.hpp", files)
        self.assertFalse(any(p.is_relative_to(root / "tests") for p in files))

    def test_repository_android_builder_requests_16kib_page_alignment(self):
        builder = (Path(__file__).resolve().parents[1] / "tools" / "build_android.py").read_text(encoding="utf-8")
        self.assertIn("'-f','-P','16','4'", builder)
        self.assertIn("'-c','-P','16','-v','4'", builder)
        self.assertNotIn("'-f','-p','4'", builder)


if __name__ == "__main__":
    unittest.main()
