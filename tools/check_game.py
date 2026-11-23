"""Run the narrowest game check or open a checkpoint for interactive play."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tests'))
from android_scene_device import SceneDevice
from android_force_review import review
import android_render_states
import cavalry_purchase_scene
import field_delivery_scene


def executable(directory,name):
    path=directory/(name+('.exe' if sys.platform=='win32' else ''))
    if not path.is_file(): raise FileNotFoundError(f"Build the {name} CMake target first: {path}")
    return path


def checkpoints(command,inputs,cache):
    # A renderer-only edit keeps legally replayed turns available. Changes to
    # the host rules, recipe or any input consumed by that seat invalidate them.
    key=hashlib.sha256(json.dumps([str(x) for x in command]).encode())
    for path in inputs:
        key.update(hashlib.sha256(path.read_bytes()).digest())
    dest=cache/key.hexdigest();manifest=dest/'checkpoint-files.json'
    if manifest.is_file():
        hashes=json.loads(manifest.read_text(encoding='ascii'))
        if hashes and all((dest/n).is_file() and hashlib.sha256((dest/n).read_bytes()).hexdigest()==v for n,v in hashes.items()):return dest
        raise RuntimeError(f"Damaged scene cache: {dest}. Use a fresh cache to regenerate.")
    cache.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=cache) as temp:
        stage=Path(temp)/'states'
        args=[str(stage) if x=='{out}' else str(x) for x in command]
        subprocess.run(args,check=True)
        hashes={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in stage.iterdir() if p.is_file()}
        (stage/'checkpoint-files.json').write_text(json.dumps(hashes,sort_keys=True),encoding='ascii')
        try: stage.rename(dest)
        except OSError:
            if not manifest.is_file():raise
    return dest


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('scope',choices=('field-rules','field-view','forces','losses','city','cavalry-ui','play'))
    p.add_argument('--assets',type=Path);p.add_argument('--host',type=Path);p.add_argument('--out',type=Path)
    p.add_argument('--apk',type=Path);p.add_argument('--serial');p.add_argument('--save',type=Path)
    p.add_argument('--scenario', choices=('world1805-v3.btl','world1805-theater.btl'),
                   help='World scenario that created the play checkpoint (defaults to the old world)')
    p.add_argument('--countries',nargs='+',default=['chi','hai']);p.add_argument('--inspect',type=int,nargs='*',default=[])
    p.add_argument('--compare',action='store_true',help='Compare the inspection portraits of two selected countries')
    a=p.parse_args();scope=a.scope
    if a.scenario and scope != 'play':p.error('--scenario applies to play checkpoints')
    if scope!='field-rules' and not (a.apk and a.serial):p.error('device scopes require --apk and --serial')
    if scope=='play':
        if not a.save:p.error('play requires --save')
        d=SceneDevice(a.serial);d.prepare(a.apk);d.show(d.stage(a.save, a.scenario or 'world1805-v3.btl'));return
    if not (a.assets and a.host and a.out):p.error('checks require --assets, --host and --out')
    if a.compare and not (scope=='forces' and len(set(a.countries))==len(a.countries)==2 and a.inspect):
        p.error('--compare requires two distinct countries and at least one inspection role')
    a.out.mkdir(parents=True,exist_ok=True)
    records=Path(tempfile.mkdtemp(prefix=scope+'-',dir=a.out))
    tags=a.countries if scope=='forces' else []
    inputs=[a.assets/name for name in ('content-id.txt','combat-catalog.txt','world1805-v3.btl','global/world1805.bin','global/command-centers.txt')]
    if scope in ('field-rules','field-view','cavalry-ui'):
        british=scope=='cavalry-ui';host=executable(a.host,'ew4-playthrough');recipe=ROOT/'tests/scenes'/('british-stable.txt' if british else 'french-carriage.txt')
        if british:inputs.append(a.assets/'global/1805-1.btl')
        cmd=[host,'world-scene',a.assets,int(british),1805,recipe,'{out}'];inputs.append(recipe)
    else:
        host=executable(a.host,'world-force-review');cmd=[host,a.assets,'{out}',*(tags or ['--'+scope])]
        if tags:inputs.extend(sorted((a.assets/'global').glob('1805-*.btl')))
    scene=checkpoints(cmd,[host,*inputs],a.out/'checkpoints')
    print(f"Checkpoints: {scene}\nEvidence: {records}",flush=True)
    if scope.startswith('field-'):
        field_delivery_scene.read_chain(scene)
        if scope=='field-rules':
            field_delivery_scene.replay_arrival(scene,host,a.assets);return
    if scope=='forces':
        review(a.serial,a.apk,scene,records,tags,a.inspect)
        if a.compare:
            for role in a.inspect:
                subprocess.run([sys.executable,str(ROOT/'tests/android_delivery_opening.py'),'--compare-muster',
                                *(str(records/tag/f'unit-{role}.rgb') for tag in tags)],check=True)
        return
    d=SceneDevice(a.serial);d.prepare(a.apk)
    if scope=='field-view':field_delivery_scene.verify(d,scene,records,host,a.assets)
    elif scope=='cavalry-ui':cavalry_purchase_scene.run(d,scene,records,host,a.assets)
    else:android_render_states.run(d,scene,records)


if __name__=='__main__': main()
