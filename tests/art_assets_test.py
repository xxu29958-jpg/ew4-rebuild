"""Run with MEISHU_ROOT pointing at the reviewed independent production checkout."""
import hashlib
import json
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / 'tools'))
from art_assets import stage_artwork


class ArtStagingTests(unittest.TestCase):
    def setUp(self):
        self.production = Path(os.environ['MEISHU_ROOT']).resolve()
        self.temp = tempfile.TemporaryDirectory(prefix='art-staging-')
        self.destination = Path(self.temp.name) / 'artwork'

    def tearDown(self):
        self.temp.cleanup()

    def test_complete_batch_matches_runtime_files(self):
        report = stage_artwork(self.production, self.production / 'samples/manifest.json', self.destination)
        self.assertEqual(report['validation']['asset_count'], 27)
        self.assertEqual(report['bindings']['bindings']['preview/unit/1'], 'units.infantry.line')
        self.assertEqual(report['bindings']['deferred'], {})
        for relative, digest in report['files'].items():
            self.assertEqual(hashlib.sha256((self.destination / relative).read_bytes()).hexdigest(), digest)
        self.assertFalse((self.destination / 'tools').exists())

    def test_partial_submission_has_explicit_deferred_bindings(self):
        production = Path(self.temp.name) / 'production'
        shutil.copytree(self.production / 'tools', production / 'tools')
        shutil.copytree(self.production / 'schemas', production / 'schemas')
        batch = production / 'submission'
        batch.mkdir()
        manifest = json.loads((self.production / 'samples/manifest.json').read_text(encoding='utf-8'))
        manifest['assets'] = [item for item in manifest['assets'] if item['id'] == 'ui.panel.command']
        manifest.pop('preview', None)
        theme = json.loads((self.production / 'samples/theme.json').read_text(encoding='utf-8'))
        del theme['global_visual']
        (batch / 'theme.json').write_text(json.dumps(theme), encoding='utf-8')
        (batch / 'manifest.json').write_text(json.dumps(manifest), encoding='utf-8')
        shutil.copyfile(self.production / 'samples/sources.json', batch / 'sources.json')
        for item in manifest['assets']:
            target = batch / item['file']
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(self.production / 'samples' / item['file'], target)
        report = stage_artwork(production, batch / 'manifest.json', self.destination)
        self.assertEqual(set(report['bindings']['bindings']), {'ui/form_back.png', 'ui/board_resources.png'})
        self.assertIn('preview/unit/1', report['bindings']['deferred'])

    def test_failed_validation_never_stages(self):
        production = Path(self.temp.name) / 'production'
        shutil.copytree(self.production, production, ignore=shutil.ignore_patterns('.git', '__pycache__'))
        (production / 'samples/maps/maps.terrain.plain.png').write_bytes(b'not a PNG')
        with self.assertRaisesRegex(ValueError, 'SHA-256 mismatch'):
            stage_artwork(production, production / 'samples/manifest.json', self.destination)
        self.assertFalse(self.destination.exists())

    def test_unmapped_legal_batch_still_loads_for_preview(self):
        report = stage_artwork(self.production, self.production / 'submissions/interface-test-b/manifest.json', self.destination)
        self.assertEqual(report['validation']['asset_count'], 2)
        self.assertEqual(report['bindings']['bindings'], {})
        self.assertEqual(len(report['bindings']['deferred']), 15)


if __name__ == '__main__':
    unittest.main()
