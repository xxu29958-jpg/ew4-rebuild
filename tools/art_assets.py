"""Codex-owned bridge from the independently validated artwork package to Android.

Only this repository knows game slots. The production repository owns the format
validator, which is used unchanged for both Claude submissions and this staging.
"""
import hashlib
import importlib.util
import json
import shutil
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


def stage_artwork(production_root, manifest_path, destination):
    production_root = Path(production_root).resolve()
    manifest_path = Path(manifest_path).resolve()
    destination = Path(destination).resolve()
    if not manifest_path.is_relative_to(production_root):
        raise ValueError('Artwork manifest must belong to the reviewed production checkout')
    spec = importlib.util.spec_from_file_location('meishu_validate', production_root / 'tools/validate.py')
    validator = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(validator)
    report = validator.validate(manifest_path)
    manifest = validator.read_json(manifest_path)
    mapping = json.loads((REPO / 'artwork/bindings.json').read_text(encoding='utf-8'))
    if mapping['version'] != 1:
        raise ValueError('Unsupported internal artwork binding version')
    ids = {entry['id'] for entry in manifest['assets']}
    active = {}
    deferred = {}
    for slot, identifier in mapping['bindings'].items():
        if identifier in ids:
            active[slot] = identifier
        else:
            deferred[slot] = identifier
    if destination.exists():
        raise ValueError('Artwork staging destination must be new: ' + str(destination))
    destination.mkdir(parents=True)
    files = [manifest_path, manifest_path.parent / manifest['theme'], manifest_path.parent / manifest['sources']]
    if 'preview' in manifest:
        files.append(manifest_path.parent / manifest['preview'])
    files.extend(manifest_path.parent / entry['file'] for entry in manifest['assets'])
    staged = {}
    for path in files:
        relative = path.relative_to(manifest_path.parent)
        if path == manifest_path:
            relative = Path('manifest.json')
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
        staged[relative.as_posix()] = hashlib.sha256(target.read_bytes()).hexdigest()
    for entry in manifest['assets']:
        if staged[entry['file']] != entry['sha256']:
            raise ValueError('Artwork changed during staging: ' + entry['id'])
    bindings = {'version': 1, 'theme_id': manifest['theme_id'], 'bindings': active, 'deferred': deferred,
                'animation_states': mapping['animation_states']}
    target = destination / 'bindings.json'
    target.write_text(json.dumps(bindings, ensure_ascii=False, indent=2) + '\n', encoding='utf-8', newline='\n')
    staged['bindings.json'] = hashlib.sha256(target.read_bytes()).hexdigest()
    return {'validation': report, 'files': staged, 'bindings': bindings,
            'validator_sha256': hashlib.sha256((production_root / 'tools/validate.py').read_bytes()).hexdigest(),
            'schemas': {path.name: hashlib.sha256(path.read_bytes()).hexdigest()
                        for path in sorted((production_root / 'schemas').glob('*.json'))},
            'mapping_sha256': hashlib.sha256((REPO / 'artwork/bindings.json').read_bytes()).hexdigest()}
