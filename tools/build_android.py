"""Build the independent Android app using the installed SDK/NDK, no Gradle downloads.

Private reference assets are explicit inputs. Only known data files are staged;
original SO/DEX/JAR files are never traversed into the application package.
"""
from pathlib import Path
import struct
import argparse, hashlib, json, os, shutil, subprocess, xml.etree.ElementTree as ET, zipfile
from compile_tactical_world import SCENARIO as WORLD_SCENARIO, THEATER_SCENARIO, compile_world
from profile_assets import stage_profile_assets
from presentation_assets import stage_presentation
from classic_scenarios import classic_scenario_paths
from art_assets import stage_artwork
from campaign_print_assets import compile_towns, verify_print
from apk_archive import APK_ENTRY_TIME, assemble_apk

parser = argparse.ArgumentParser()
parser.add_argument('--assets', type=Path, required=True)
parser.add_argument('--catalog', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--build-root', type=Path, required=True)
parser.add_argument('--keystore', type=Path, required=True)
parser.add_argument('--art-production', type=Path)
parser.add_argument('--art-manifest', type=Path)
parser.add_argument('--application-id', default='org.ew4.rebuild')
parser.add_argument('--challenge-save', type=Path, help='Optional local first-launch theater checkpoint')
parser.add_argument('--candidate-1805', action='store_true', help='Select the integrated enhanced AI for 1805')
parser.add_argument('--with-global-expansion', action='store_true', help='Include the non-original 1805 global map')
parser.add_argument('--sdk', type=Path, default=Path(os.environ['LOCALAPPDATA'])/'Android/Sdk')
parser.add_argument('--cmake', type=Path, default=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'))
parser.add_argument('--ninja', type=Path, help='Defaults to the Ninja bundled beside the selected CMake')
args = parser.parse_args()
if bool(args.art_production) != bool(args.art_manifest):
    parser.error('--art-production and --art-manifest must be provided together')
if args.application_id != 'org.ew4.rebuild' and not args.application_id.startswith('org.ew4.rebuild.art'):
    parser.error('Test application ID must use the isolated org.ew4.rebuild.art namespace')
if args.challenge_save and not (args.candidate_1805 and args.with_global_expansion and
                                args.application_id == 'org.ew4.rebuild.art.candidate1805'):
    parser.error('Challenge saves require the isolated 1805 candidate and world content')
repo = Path(__file__).resolve().parents[1]
out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
sdk = args.sdk; bt = sdk/'build-tools/36.0.0'; android = sdk/'platforms/android-36/android.jar'
cmake = args.cmake.resolve()
ninja = args.ninja.resolve() if args.ninja else cmake.parents[2]/'Ninja/ninja.exe'
if not ninja.is_file():
    parser.error('Ninja was not found beside CMake; supply --ninja with the executable path')
ndk = sdk/'ndk/26.3.11579264'
jdk = Path(shutil.which('javac')).parent

def run(command, label):
    result = subprocess.run(list(map(str, command)), capture_output=True, text=True, timeout=240)
    (out/(label+'.log')).write_text(repr(list(map(str,command)))+'\n'+result.stdout+result.stderr+'\nEXIT '+str(result.returncode),encoding='utf-8')
    if result.returncode: raise RuntimeError(label+'\n'+result.stdout[-3000:]+result.stderr[-3000:])
    print(label, flush=True)

assets = out/'assets'; assets.mkdir()
copied = {}
def stage(source, name):
    if Path(name).suffix.lower() in ['.so','.dex','.jar']: raise ValueError('Executable reference content refused')
    shutil.copyfile(source,assets/name)
    copied[name] = hashlib.sha256((assets/name).read_bytes()).hexdigest()
stage(args.catalog, 'combat-catalog.txt')
for name in ['europe.bin','america.bin']:
    stage(args.assets/name,name)
stage(args.assets/'zh_CN.lproj/stringtable_cn.ini','strings.ini')
strings={}
for line in (assets/'strings.ini').read_text(encoding='utf-8').splitlines():
    if '=' in line:
        key,value=line.split('=',1); strings[key]=value
entries={element.attrib['file']:element.attrib for element in ET.parse(args.assets/'def_battlelist.xml').getroot() if 'file' in element.attrib}
scenarios=[]
for path in classic_scenario_paths(args.assets, entries):
    stage(path,path.name)
    entry=entries.get(path.name,{})
    key=entry.get('name',path.stem)
    scenarios.append({'file':path.name,'title':strings.get('name_'+key,path.name),'original_hidden':entry.get('hide','0')})
(assets/'scenario-files.txt').write_text('\n'.join(item['file'] for item in scenarios)+'\n',encoding='utf-8')
(assets/'scenarios.json').write_text(json.dumps(scenarios,ensure_ascii=False),encoding='utf-8')
for name in ['scenario-files.txt','scenarios.json']:
    copied[name]=hashlib.sha256((assets/name).read_bytes()).hexdigest()
pack_id=hashlib.sha256(json.dumps(copied,sort_keys=True,separators=(',',':')).encode()).hexdigest()
(assets/'content-id.txt').write_text(pack_id,encoding='ascii')

# Tutorial commands are data, interpreted by the independent C++ runtime. Keep
# their identity outside the existing battle pack so old saves remain readable.
tutorial_sources = {}
tutorial_compiled = {}
for index in (1, 2):
    source = args.assets / f'tutorials_script{index}.xml'
    commands = list(ET.parse(source).getroot())
    lines = [f'EW4-TUTORIAL 1 {len(commands)}']
    for command in commands:
        if command.tag != 'cmd': raise ValueError('Unexpected tutorial XML element')
        a = command.attrib
        values = [int(a.get(key, default)) for key, default in
                  [('id', -1), ('row', -1), ('x', 0), ('y', 0), ('w', 0), ('h', 0)]]
        lines.append(json.dumps(a['name']) + ' ' + ' '.join(map(str, values)) + ' ' +
                     json.dumps(a.get('string', '')))
    name = f'tutorial{index}.txt'
    (assets/name).write_text('\n'.join(lines) + '\n', encoding='ascii')
    tutorial_sources[source.name] = hashlib.sha256(source.read_bytes()).hexdigest()
    tutorial_compiled[name] = hashlib.sha256((assets/name).read_bytes()).hexdigest()
(out/'tutorial-sources.json').write_text(json.dumps(tutorial_sources, indent=2))

# Keep the optional local save outside the content fingerprint it references.
challenge = None
if args.challenge_save:
    data = args.challenge_save.read_bytes()
    if not data or len(data) > 64 * 1024 * 1024 or args.challenge_save.suffix != '.ew4save':
        parser.error('Expected a local .ew4save')
    (assets/'challenge.ew4save').write_bytes(data)
    challenge = hashlib.sha256(data).hexdigest()

profile_assets, campaign_titles, item_entries = stage_profile_assets(args.assets, assets, entries, strings)
profile_id = profile_assets['recruitment.txt']
labels = {'cards': {}, 'commanders': {}, 'scenarios': campaign_titles, 'campaignLines': {}, 'items': {}}
for e in item_entries:
    labels['items'][e['id']] = strings.get('name_'+e['name'], e['name'])
for line_index, entry in enumerate(ET.parse(args.assets/'def_battleline.xml').getroot()):
    key = entry.attrib['name']
    labels['campaignLines'][str(line_index)] = strings.get('name_'+key,key)
for card in ET.parse(args.assets/'def_card.xml').getroot():
    data = card.attrib
    key = data.get('army', data['name'])
    name = strings.get('name_'+key, {'Upgrade Construction':'建筑升级', 'Training':'训练', 'Troopship':'运输船'}.get(key,key))
    if data['type'] == 'recruit': name += ' · 编队 '+str(int(data['grade'])+1)
    labels['cards'][data['id']] = name
for commander in ET.parse(args.assets/'def_commander.xml').getroot():
    data = commander.attrib
    labels['commanders'][data['id']] = strings.get('name_'+data['name'],data['name'])
for item in scenarios:
    file = item['file']
    if file.startswith('conquest'):
        labels['scenarios'][file] = strings['text_conquest_age_'+Path(file).stem.removeprefix('conquest')]
verify_print()
from board_surface import classic_surface
for board in ("europe","america"):
    classic_surface(assets/(board+".bin"),assets/"relief"/board,args.assets/"def_mapterrain.xml")
world_visuals = None
nation_labels = []
if args.with_global_expansion:
    world_visuals = compile_world(args.assets, repo/'assets_global/global_world_768x384.ewg3', assets)
    theater_visuals = compile_world(args.assets, repo/'assets_global/global_world_768x384.ewg3', assets, theater=True)
    for section, records in theater_visuals.items():
        if world_visuals[section].keys() & records.keys():
            raise ValueError(f'Theater map collides with existing {section}')
        world_visuals[section].update(records)
    labels['scenarios'][THEATER_SCENARIO] = '1805 战区地图'
    labels['scenarios'][WORLD_SCENARIO] = '1805 世界征服'
    for opening in json.loads((assets/'global/opening.json').read_text(encoding='utf8')):
        key = 'name_'+opening['country']
        if key not in strings:
            nation_labels.append(key+'='+opening['label'].split(' · ',1)[0])
(assets/'nation-names.ini').write_text('\n'.join(nation_labels)+'\n',encoding='utf8')
(assets/'ui-labels.json').write_text(json.dumps(labels,ensure_ascii=False),encoding='utf-8')
presentation = {'ui-labels.json': hashlib.sha256((assets/'ui-labels.json').read_bytes()).hexdigest()}
visual_receipt = stage_presentation(args.assets, assets/'visual', world_visuals)
shutil.copyfile(repo/'docs/TERRAIN-SOURCES.txt',assets/'visual/terrain-sources.txt')
presentation['visual/terrain-sources.txt']=hashlib.sha256((assets/'visual/terrain-sources.txt').read_bytes()).hexdigest()
presentation.update({'visual/'+name: digest for name,digest in visual_receipt['outputs'].items()})
(out/'presentation-manifest.json').write_text(json.dumps(visual_receipt,ensure_ascii=False,indent=2),encoding='utf-8')
artwork_receipt = None
if args.art_production:
    artwork_receipt = stage_artwork(args.art_production, args.art_manifest, assets/'artwork')
    presentation.update({'artwork/' + name: digest for name, digest in artwork_receipt['files'].items()})

world_files = set()
if args.with_global_expansion:
    from operation_theatres import THEATRES
    from world_tactical_1805 import COUNTRIES
    for scenario, folder in ((WORLD_SCENARIO, "global"), (THEATER_SCENARIO, "theater")):
        world_files.add(scenario)
        files = {"settlements.json", "map-credits.txt", "landscape.png", "world1805.bin", "opening.json",
                 "command-centers.txt", "overview.png", "coast.png", "territories.png",
                 "operations/index.json", "operations/live.json", "relief/index.json",
                 "relief/land-mask.png", "relief/structure-anchors.json"}
        if scenario == THEATER_SCENARIO:
            files.add("command-roster.txt")
        files.update(f"1805-{i}.btl" for i in range(1,len(COUNTRIES)))
        files.update(f"operations/live-{region}.png" for region in THEATRES)
        chart = json.loads((assets/folder/"operations/index.json").read_text(encoding="utf8"))
        files.update("operations/"+name+".png" for name in chart["sheets"].values())
        relief = json.loads((assets/folder/"relief/index.json").read_text())
        step = relief["step"]
        for y in range(0,relief["height"],step):
            for x in range(0,relief["width"],step):
                files.add(f"relief/{x//step}-{y//step}.jpg")
        world_files.update(folder+"/"+name for name in files)
    for name in sorted(world_files):
        presentation[name] = hashlib.sha256((assets/name).read_bytes()).hexdigest()

for board in ("europe","america"):
    root = assets/"relief"/board
    index = json.loads((root/"index.json").read_text())
    step = index["step"]
    names = ["index.json","land-mask.png","structure-anchors.json"]+[f"{x//step}-{y//step}.jpg" for y in range(0,index["height"],step) for x in range(0,index["width"],step)]
    for name in names:
        presentation[f"relief/{board}/{name}"] = hashlib.sha256((root/name).read_bytes()).hexdigest()
libraries=[]
# Keep the qualified NDK Release defaults (-g, -O3, -DNDEBUG). Canonical
# debug paths remove build-directory identity without changing __FILE__ or code.
native_flags = ('-fdebug-compilation-dir=/ew4-build '
                f'"-fdebug-prefix-map={repo.as_posix()}=/ew4-source" '
                f'"-fdebug-prefix-map={ndk.as_posix()}=/android-ndk"')
for abi,target in [('x86_64','android-x86_64'),('arm64-v8a','android-arm64')]:
    run([cmake,'-S',repo,'-B',args.build_root/target,'-G','Ninja',
         '-DCMAKE_MAKE_PROGRAM:FILEPATH='+str(ninja),
         '-DCMAKE_TOOLCHAIN_FILE:FILEPATH='+str(ndk/'build/cmake/android.toolchain.cmake'),
         '-DANDROID_ABI='+abi,'-DANDROID_PLATFORM=android-26','-DANDROID_STL=c++_static',
         '-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=OFF','-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
         '-DEW4_WITH_GLOBAL_EXPANSION=OFF',
         '-DEW4_1805_CANDIDATE='+('ON' if args.candidate_1805 else 'OFF'),
         '-DCMAKE_CXX_FLAGS:STRING='+native_flags,'-DCMAKE_CXX_FLAGS_RELEASE:STRING='],
        'configure-'+abi)
    run([cmake,'--build',args.build_root/target,'--target','ew4_android','-j','4'],'native-'+abi)
    source=args.build_root/target/'libew4_android.so'
    libraries.append((source,'lib/'+abi+'/libew4_android.so'))
    run([sdk/'ndk/26.3.11579264/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-readelf.exe','-d',source],'dependencies-'+abi)
    if 'libeuropean-war-4' in (out/('dependencies-'+abi+'.log')).read_text():raise ValueError('Original library dependency')
    run([sdk/'ndk/26.3.11579264/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-objdump.exe','-p',source],'elf-align-'+abi)
    load_lines=[ln.strip() for ln in (out/('elf-align-'+abi+'.log')).read_text().splitlines() if ln.strip().startswith('LOAD ')]
    if not load_lines or any('align 2**14' not in ln and 'align 2**15' not in ln and 'align 2**16' not in ln for ln in load_lines):
        raise ValueError(f'ELF PT_LOAD 16-KiB alignment check failed for {abi}: {load_lines}')
classes=out/'classes'; classes.mkdir()
sources=sorted((repo/'android/java').rglob('*.java'))
run([jdk/'javac.exe','-encoding','UTF-8','--release','8','-classpath',android,'-d',classes,*sources],'javac')
run([jdk/'jar.exe','--create','--file',out/'classes.jar','-C',classes,'.'],'jar')
dex=out/'dex'; dex.mkdir()
run([jdk/'java.exe','-cp',bt/'lib/d8.jar','com.android.tools.r8.D8','--min-api','26','--lib',android,'--output',dex,out/'classes.jar'],'d8')
manifest_tree = ET.parse(repo/'android/AndroidManifest.xml')
manifest_tree.getroot().set('package', args.application_id)
if args.candidate_1805:
    manifest_tree.getroot().find('application').set('{http://schemas.android.com/apk/res/android}label', '1805 · 战区挑战')
for activity in manifest_tree.getroot().find('application').findall('activity'):
    key = '{http://schemas.android.com/apk/res/android}name'
    if activity.get(key).startswith('.'):
        activity.set(key, 'org.ew4.rebuild' + activity.get(key))
application_manifest = out/'AndroidManifest.xml'
manifest_tree.write(application_manifest, encoding='utf-8', xml_declaration=True)
resource_args = []
if args.with_global_expansion:
    vector_dir = out/'vector-res'
    compile_towns(vector_dir)
    flat = out/'settlement-res.zip'
    run([bt/'aapt2.exe','compile','--dir',vector_dir,'-o',flat],'compile-settlement-vectors')
    resource_args = ['-R',flat]
run([bt/'aapt2.exe','link',*resource_args,'-o',out/'base.apk','--manifest',application_manifest,'-I',android,'-A',assets,'-0','wav','-0','mp3','-0','ewg3','--auto-add-overlay'],'aapt2')
assemble_apk(out/'base.apk', out/'unsigned.apk',
             [*libraries, *((path, path.name) for path in sorted(dex.glob('classes*.dex')))])
run([bt/'zipalign.exe','-f','-P','16','4',out/'unsigned.apk',out/'aligned.apk'],'zipalign')
if not args.keystore.exists():
    args.keystore.parent.mkdir(parents=True,exist_ok=True)
    run([jdk/'keytool.exe','-genkeypair','-keystore',args.keystore,'-storepass','android','-alias','rebuild-dev','-keypass','android',
         '-keyalg','RSA','-keysize','2048','-validity','10000','-dname','CN=EW4 Independent Development'],'keytool')
apk=out/'ew4-independent-dev.apk'
run([jdk/'java.exe','-jar',bt/'lib/apksigner.jar','sign','--ks',args.keystore,'--ks-pass','pass:android','--key-pass','pass:android','--out',apk,out/'aligned.apk'],'sign')
run([bt/'zipalign.exe','-c','-P','16','-v','4',apk],'verify-alignment')
run([jdk/'java.exe','-jar',bt/'lib/apksigner.jar','verify','--verbose',apk],'verify-signature')
with zipfile.ZipFile(apk) as archive:
    names=archive.namelist()
    expected_global = {'assets/'+name for name in world_files} if args.with_global_expansion else set()
    actual_global = {name for name in names if name in ('assets/'+WORLD_SCENARIO, 'assets/'+THEATER_SCENARIO) or
                     (name.startswith(('assets/global/', 'assets/theater/')) and not name.endswith('/'))}
    if actual_global != expected_global:
        raise ValueError('Packaged tactical conquest assets differ from selected edition')
    assert sorted(n for n in names if n.endswith('.so'))==sorted(name for _,name in libraries)
    assert all(not n.startswith('assets/') or not n.endswith(('.so','.dex','.jar')) for n in names)
    if challenge and hashlib.sha256(archive.read('assets/challenge.ew4save')).hexdigest() != challenge:
        raise ValueError('Packaged challenge checksum mismatch')
    assert archive.testzip() is None
source_files=[repo/'CMakeLists.txt',*sources,repo/'android/AndroidManifest.xml',*sorted((repo/'android').glob('*.cpp')),*sorted((repo/'android').glob('*.hpp')),*sorted((repo/'cmake').glob('*.cmake')),*sorted((repo/'src').rglob('*.hpp')),*sorted((repo/'src').rglob('*.cpp')),Path(__file__),repo/'tools/presentation_assets.py']
receipt={'apk_sha256':hashlib.sha256(apk.read_bytes()).hexdigest(),'content_id':pack_id,'profile_content_id':profile_id,'profile_assets':profile_assets,'assets':copied,'presentation':presentation,
         'candidate_1805':args.candidate_1805, 'challenge_sha256':challenge,
         'enhanced_theater_operators':'11' if args.candidate_1805 else '00',
         'edition':'classic-with-global-expansion' if args.with_global_expansion else 'classic',
         'sources':{str(p.relative_to(repo)):hashlib.sha256(p.read_bytes()).hexdigest() for p in source_files},
         'libraries':{name:hashlib.sha256(path.read_bytes()).hexdigest() for path,name in libraries},
         'original_executable_content':'Excluded by data allowlist and final ZIP/dependency inspection',
         'qualification':'Development APK built; installation and gameplay still need verification'}
receipt['tutorials'] = {'source_xml': tutorial_sources, 'compiled_data': tutorial_compiled}
receipt['artwork'] = artwork_receipt
receipt['application_id'] = args.application_id
receipt['native_build'] = {'ndk_version': '26.3.11579264', 'api': 26, 'stl': 'c++_static',
                          'type': 'Release', 'extra_cxx_flags': native_flags,
                          'build_root': str(args.build_root.resolve()),
                          'cmake': str(cmake), 'ninja': str(ninja),
                          'ndk_properties': (ndk/'source.properties').read_text(encoding='utf-8')}
receipt['archive'] = {'entry_time': APK_ENTRY_TIME, 'entry_order': 'lexicographic',
                      'payload_compression_types_preserved': True, 'deflate_level': 9}
for path in (*sorted(p for p in (repo/'artwork/interfaces').rglob('*') if p.is_file()), *sorted(p for p in (repo/'artwork/v25').rglob('*') if p.is_file()), repo/'tools/compile_art_interfaces.py', repo/'tools/generate_v25_plates.py', *sorted(p for p in (repo/'artwork/campaign-field').rglob('*') if p.is_file()), *sorted((repo/'artwork/miniatures').glob('*')),repo/'tools/danube_crossings.py', repo/'tools/compile_field_plates.py',repo/'tools/settlement_footprint.py',repo/'tools/restore_miniatures.py', *sorted((repo/'artwork/field').glob('*')), repo/'tools/trace_field_art.py', *sorted((repo/'assets_global/terrain-detail').glob('*.png')), repo/'tools/prepare_regional_relief.py', repo/'tools/board_surface.py', repo/'tools/board_landforms.py', repo/'tools/board_geography.py', repo/'tools/board_rivers.py', repo/'tools/world_operations.py', repo/'tools/operation_theatres.py', repo/'tools/world_physical.py', repo/'assets_global/physical-shores.json.gz', repo/'assets_global/physical-land.jpg', repo/'assets_global/terrain-heights.png', repo/'artwork/relief/landforms.png', repo/'tools/compile_tactical_world.py', repo/'tools/world_formations.py', repo/'tools/world_waterways.py', repo/'tools/prepare_campaign_figures.py', repo/'tools/prepare_service_models.py', repo/'assets_global/rivers-1805.json.gz', repo/'tools/world_lowlands.py', repo/'assets_global/open-grasslands.png', repo/'tools/world_regional_powers.py',repo/'tools/world_economy.py',repo/'assets_global/districts_1805.csv',repo/'tools/world_national_openings.py',repo/'tools/world_sovereignty.py',repo/'tools/world_precipitation.py',repo/'assets_global/annual-rainfall.png', repo/'tools/world_settlements.py', repo/'tools/world_landscape.py', repo/'tools/world_print.py', repo/'assets_global/cartography_materials.jpg', repo/'tools/campaign_print_assets.py', repo/'artwork/print/production.json', repo/'artwork/frontispiece.jpg', repo/'artwork/campaign_print.jpg', repo/'docs/HISTORICAL-CITIES-1805.md', repo/'assets_global/earth_shading_50m.jpg', repo/'assets_global/chart_rivers.json', repo/'assets_global/settlements_1805.csv', repo/'tools/world_overview.py', repo/'tools/world_coast.py', repo/'tools/world_tactical_1805.py', repo/'tools/world_geography.py', repo/'tools/art_assets.py', repo/'tools/apk_archive.py', repo/'tools/profile_assets.py', repo/'tools/classic_scenarios.py', repo/'artwork/bindings.json'):
    receipt['sources'][path.relative_to(repo).as_posix()] = hashlib.sha256(path.read_bytes()).hexdigest()
(out/'build-manifest.json').write_text(json.dumps(receipt,ensure_ascii=False,indent=2),encoding='utf-8')
# Keep the signed, verified APK and its receipt; failed builds retain their
# intermediate files because execution never reaches this point.
for intermediate in ('base.apk', 'unsigned.apk', 'aligned.apk'):
    (out/intermediate).unlink()
print(str(apk));print(receipt['apk_sha256'])
