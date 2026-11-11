"""Build the independent Android app using the installed SDK/NDK, no Gradle downloads.

Private reference assets are explicit inputs. Only known data files are staged;
original SO/DEX/JAR files are never traversed into the application package.
"""
from pathlib import Path
import struct
import argparse, hashlib, json, os, shutil, subprocess, xml.etree.ElementTree as ET, zipfile
from presentation_assets import stage_presentation
from art_assets import stage_artwork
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
parser.add_argument('--sdk', type=Path, default=Path(os.environ['LOCALAPPDATA'])/'Android/Sdk')
parser.add_argument('--cmake', type=Path, default=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'))
parser.add_argument('--ninja', type=Path, help='Defaults to the Ninja bundled beside the selected CMake')
args = parser.parse_args()
if bool(args.art_production) != bool(args.art_manifest):
    parser.error('--art-production and --art-manifest must be provided together')
if args.application_id != 'org.ew4.rebuild' and not args.application_id.startswith('org.ew4.rebuild.art'):
    parser.error('Test application ID must use the isolated org.ew4.rebuild.art namespace')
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
for path in sorted(args.assets.glob('*.btl')):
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

# Supplemental profile rules are bound separately so existing battle saves
# retain their original content identity. Not an original academy offer roll.
recruits = [(int(e.attrib['id']), int(e.attrib['price']))
            for e in ET.parse(args.assets/'def_commander.xml').getroot()
            if e.attrib.get('drawlots') == '1' and 'price' in e.attrib]
recruitment = 'EW4-RECRUITMENT 1 '+str(len(recruits))+'\n'+''.join(f'{i} {p}\n' for i,p in recruits)
(assets/'recruitment.txt').write_text(recruitment, encoding='ascii')
profile_id = hashlib.sha256(recruitment.encode('ascii')).hexdigest()
(assets/'profile-content-id.txt').write_text(profile_id, encoding='ascii')

# The original academy also draws unpriced high-star commanders, sold for badges.
# Preserve the old recruitment identity for existing profiles.
badge_prices = [0, 0, 0, 3, 3, 4, 6, 8]
academy_rows = []
for e in ET.parse(args.assets/'def_commander.xml').getroot():
    if e.get('drawlots') != '1':
        continue
    star = int(e.get('star'))
    if not 1 <= star <= len(badge_prices):
        raise ValueError('Unverified academy star price: '+str(star))
    academy_rows.append((int(e.get('id')), star, int(e.get('price', '0')), badge_prices[star-1]))
academy_rows.sort()
academy = 'EW4-ACADEMY 1 '+str(len(academy_rows))+'\n'+''.join(' '.join(map(str,row))+'\n' for row in academy_rows)
(assets/'academy.txt').write_text(academy, encoding='ascii')
academy_id = hashlib.sha256(academy.encode('ascii')).hexdigest()
(assets/'academy-content-id.txt').write_text(academy_id, encoding='ascii')

# Campaign progress has its own immutable data identity. Battle assets and the
# already deployed recruitment identity remain byte-for-byte compatible.
campaign_rows = []
campaign_titles = {}
for entry in entries.values():
    if not entry['file'].startswith('campaign'):
        continue
    line, mission = (int(n)-1 for n in entry['name'].split(' zone '))
    countries = entry.get('countries', '-').split(',')
    for alternate, key in enumerate(['file', 'file2']):
        if key not in entry:
            continue
        filename = entry[key]
        header = struct.unpack('<18i', (args.assets/filename).read_bytes()[:72])
        campaign_rows.append(f"{filename} {line} {mission} {entry.get('hide','0')} {alternate} "
                             f"{int(len(countries)>1)} {header[12]} {header[13]} {countries[alternate]}")
        campaign_titles[filename] = strings.get('name_'+entry['name'],filename)
campaign_text = 'EW4-CAMPAIGNS 1 '+str(len(campaign_rows))+'\n'+'\n'.join(campaign_rows)+'\n'
(assets/'campaigns.txt').write_text(campaign_text, encoding='ascii')
campaign_id = hashlib.sha256(campaign_text.encode('ascii')).hexdigest()
(assets/'campaign-content-id.txt').write_text(campaign_id, encoding='ascii')

# Campaign technology has a separate identity; upgrading an existing career
# preserves its original byte backups and initializes only this previously absent state.
technology_prices = [[0, 3, 6, 12], [1, 4, 7, 13], [2, 5, 8, 14], [3, 6, 9, 15], [4, 7, 10, 16], [8, 9, 12, 18], [0, 4, 8, 15], [3, 6, 10, 17], [6, 8, 12, 19], [9, 10, 14, 21], [0, 5, 10, 18], [4, 7, 12, 20], [7, 9, 14, 22], [10, 11, 16, 24], [0, 6, 12, 21], [5, 8, 14, 23], [8, 10, 16, 25], [11, 12, 18, 27], [0, 12, 18, 22], [6, 15, 20, 25], [12, 20, 25, 30], [0, 10, 16, 20], [0, 8, 16, 24], [0, 15, 25, 35], [0, 12, 20, 30], [0, 8, 12, 16]]
technology_levels = [[0] * 26 for _ in range(6)]
seen = set()
for zone in ET.parse(args.assets/'def_warzonetech.xml').getroot():
    line = int(zone.get('id'))
    for entry in zone:
        key = (line, int(entry.get('id')))
        if key in seen or not 0 <= key[0] < 6 or not 0 <= key[1] < 26:
            raise ValueError('Invalid campaign technology definition')
        seen.add(key)
        technology_levels[key[0]][key[1]] = int(entry.get('level'))
if len(seen) != 156:
    raise ValueError('Incomplete campaign technology baseline')
technology_text = 'EW4-TECHNOLOGY-CATALOG 1\n' + ''.join(
    ' '.join(map(str,row))+'\n' for row in technology_levels + technology_prices)
(assets/'technology.txt').write_text(technology_text, encoding='ascii')
(assets/'technology-content-id.txt').write_text(hashlib.sha256(technology_text.encode('ascii')).hexdigest(), encoding='ascii')

# The six real selection entries use their filename number as the original
# SelConquest index. Continent comes from the referenced map definition.
continents = {'europe': 0, 'america': 1, 'asia': 2}
map_continents = {int(e.attrib['id']): continents[e.attrib['continent']]
                  for e in ET.parse(args.assets/'def_map.xml').getroot()}
conquest_rows = []
for index in range(6):
    filename = f'conquest{index+1}.btl'
    header = struct.unpack('<18i', (args.assets/filename).read_bytes()[:72])
    conquest_rows.append(f'{filename} {index} {map_continents[header[1]]}')
princesses = sorted((e.attrib for e in ET.parse(args.assets/'def_princess.xml').getroot()), key=lambda e:int(e['id']))
conquest_text = 'EW4-CONQUESTS 1 6\n'+'\n'.join(conquest_rows)+'\n'+''.join(
    f"{p['id']} {p['commanderid']} {continents[p['continent']]} {p['reignyears']}\n" for p in princesses)
(assets/'conquests.txt').write_text(conquest_text, encoding='ascii')
conquest_id = hashlib.sha256(conquest_text.encode('ascii')).hexdigest()
(assets/'conquest-content-id.txt').write_text(conquest_id, encoding='ascii')

# Presentation labels do not change rule data or invalidate an existing save.
# Keep their hashes in the build receipt separately from the rule content ID.
item_entries = [e.attrib for e in ET.parse(args.assets/'def_item.xml').getroot()]
item_text = 'EW4-ITEMS 1 '+str(len(item_entries))+'\n'+''.join(
    f"{e['id']} {e['price']} {e.get('consumable','0')} {e.get('flag','0')}\n"
    for e in sorted(item_entries, key=lambda e:int(e['id'])))
(assets/'items.txt').write_text(item_text, encoding='ascii')
item_id = hashlib.sha256(item_text.encode('ascii')).hexdigest()
(assets/'item-content-id.txt').write_text(item_id, encoding='ascii')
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
(assets/'ui-labels.json').write_text(json.dumps(labels,ensure_ascii=False),encoding='utf-8')
presentation = {'ui-labels.json': hashlib.sha256((assets/'ui-labels.json').read_bytes()).hexdigest()}
visual_receipt = stage_presentation(args.assets, assets/'visual')
presentation.update({'visual/'+name: digest for name,digest in visual_receipt['outputs'].items()})
(out/'presentation-manifest.json').write_text(json.dumps(visual_receipt,ensure_ascii=False,indent=2),encoding='utf-8')
artwork_receipt = None
if args.art_production:
    artwork_receipt = stage_artwork(args.art_production, args.art_manifest, assets/'artwork')
    presentation.update({'artwork/' + name: digest for name, digest in artwork_receipt['files'].items()})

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
         '-DCMAKE_CXX_FLAGS:STRING='+native_flags,'-DCMAKE_CXX_FLAGS_RELEASE:STRING='],
        'configure-'+abi)
    run([cmake,'--build',args.build_root/target,'--target','ew4_android','-j','4'],'native-'+abi)
    source=args.build_root/target/'libew4_android.so'
    libraries.append((source,'lib/'+abi+'/libew4_android.so'))
    run([sdk/'ndk/26.3.11579264/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-readelf.exe','-d',source],'dependencies-'+abi)
    if 'libeuropean-war-4' in (out/('dependencies-'+abi+'.log')).read_text():raise ValueError('Original library dependency')
classes=out/'classes'; classes.mkdir()
sources=sorted((repo/'android/java').rglob('*.java'))
run([jdk/'javac.exe','-encoding','UTF-8','--release','8','-classpath',android,'-d',classes,*sources],'javac')
run([jdk/'jar.exe','--create','--file',out/'classes.jar','-C',classes,'.'],'jar')
dex=out/'dex'; dex.mkdir()
run([jdk/'java.exe','-cp',bt/'lib/d8.jar','com.android.tools.r8.D8','--min-api','26','--lib',android,'--output',dex,out/'classes.jar'],'d8')
manifest_tree = ET.parse(repo/'android/AndroidManifest.xml')
manifest_tree.getroot().set('package', args.application_id)
for activity in manifest_tree.getroot().find('application').findall('activity'):
    key = '{http://schemas.android.com/apk/res/android}name'
    if activity.get(key).startswith('.'):
        activity.set(key, 'org.ew4.rebuild' + activity.get(key))
application_manifest = out/'AndroidManifest.xml'
manifest_tree.write(application_manifest, encoding='utf-8', xml_declaration=True)
run([bt/'aapt2.exe','link','-o',out/'base.apk','--manifest',application_manifest,'-I',android,'-A',assets,'-0','wav','-0','mp3','--auto-add-overlay'],'aapt2')
assemble_apk(out/'base.apk', out/'unsigned.apk',
             [*libraries, *((path, path.name) for path in sorted(dex.glob('classes*.dex')))])
run([bt/'zipalign.exe','-f','-p','4',out/'unsigned.apk',out/'aligned.apk'],'zipalign')
if not args.keystore.exists():
    args.keystore.parent.mkdir(parents=True,exist_ok=True)
    run([jdk/'keytool.exe','-genkeypair','-keystore',args.keystore,'-storepass','android','-alias','rebuild-dev','-keypass','android',
         '-keyalg','RSA','-keysize','2048','-validity','10000','-dname','CN=EW4 Independent Development'],'keytool')
apk=out/'ew4-independent-dev.apk'
run([jdk/'java.exe','-jar',bt/'lib/apksigner.jar','sign','--ks',args.keystore,'--ks-pass','pass:android','--key-pass','pass:android','--out',apk,out/'aligned.apk'],'sign')
run([jdk/'java.exe','-jar',bt/'lib/apksigner.jar','verify','--verbose',apk],'verify-signature')
with zipfile.ZipFile(apk) as archive:
    names=archive.namelist()
    assert sorted(n for n in names if n.endswith('.so'))==sorted(name for _,name in libraries)
    assert all(not n.startswith('assets/') or not n.endswith(('.so','.dex','.jar')) for n in names)
    assert archive.testzip() is None
source_files=[repo/'CMakeLists.txt',*sources,repo/'android/AndroidManifest.xml',*sorted((repo/'android').glob('*.cpp')),*sorted((repo/'src').rglob('*.hpp')),*sorted((repo/'src').rglob('*.cpp')),Path(__file__),repo/'tools/presentation_assets.py']
receipt={'apk_sha256':hashlib.sha256(apk.read_bytes()).hexdigest(),'content_id':pack_id,'profile_content_id':profile_id,'profile_assets':{'recruitment.txt':profile_id,'campaigns.txt':campaign_id,'items.txt':item_id,'conquests.txt':conquest_id,'academy.txt':academy_id,'technology.txt':hashlib.sha256(technology_text.encode('ascii')).hexdigest()},'assets':copied,'presentation':presentation,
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
for path in (repo/'tools/art_assets.py', repo/'tools/apk_archive.py', repo/'artwork/bindings.json'):
    receipt['sources'][path.relative_to(repo).as_posix()] = hashlib.sha256(path.read_bytes()).hexdigest()
(out/'build-manifest.json').write_text(json.dumps(receipt,ensure_ascii=False,indent=2),encoding='utf-8')
# Keep the signed, verified APK and its receipt; failed builds retain their
# intermediate files because execution never reaches this point.
for intermediate in ('base.apk', 'unsigned.apk', 'aligned.apk'):
    (out/intermediate).unlink()
print(str(apk));print(receipt['apk_sha256'])
