from pathlib import Path
import hashlib
import json
import subprocess
import sys
import zipfile
import xml.etree.ElementTree as ET

import argparse

parser=argparse.ArgumentParser(description="Build an isolated exact-payload display/AI probe; does not install or modify device data.")
parser.add_argument("build",type=Path,help="Completed tools/build_android.py output")
parser.add_argument("output",type=Path,help="New output directory")
parser.add_argument("--sdk",required=True,type=Path)
parser.add_argument("--keystore",required=True,type=Path,help="Development keystore using the build tool's android password")
parser.add_argument("--ui-driver",action="store_true",help="Build accessibility UI instrumentation instead of the JNI benchmark")
parser.add_argument("--product-grants",action="store_true",help="Build the grant transaction probe in its separate QA package")
parser.add_argument("--unit-frames",action="store_true",help="Compare composed unit frames with the original component renderer")
parser.add_argument("--test-only",action="store_true",help="Reuse the already installed exact-payload QA app; build only instrumentation")
args=parser.parse_args()
if sum([args.ui_driver,args.product_grants,args.unit_frames]) > 1: parser.error("Select only one instrumentation probe")
qa_package='org.ew4.rebuild.artgrants76' if args.product_grants else 'org.ew4.rebuild.aiperf68'
repo=Path(__file__).resolve().parents[1]
root=repo/'tests/android'
build=args.build.resolve();sdk=args.sdk.resolve();key=args.keystore.resolve()
bt=sdk/'build-tools/36.0.0';android=sdk/'platforms/android-36/android.jar'
out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)

def run(label,cmd):
    result=subprocess.run(list(map(str,cmd)),capture_output=True,text=True,encoding='utf-8',errors='replace')
    (out/(label+'.log')).write_text(result.stdout+result.stderr,encoding='utf-8')
    assert result.returncode==0,result.stdout+result.stderr
def sign(name):
    run(name+'-align',[bt/'zipalign.exe','-f','-P','16','4',out/(name+'-base.apk'),out/(name+'-aligned.apk')])
    run(name+'-sign',['java','-jar',bt/'lib/apksigner.jar','sign','--ks',key,'--ks-pass','pass:android','--key-pass','pass:android','--out',out/(name+'.apk'),out/(name+'-aligned.apk')])
    run(name+'-verify',['java','-jar',bt/'lib/apksigner.jar','verify','--verbose',out/(name+'.apk')])
    for suffix in ['-base.apk','-aligned.apk']:(out/(name+suffix)).unlink()
if not args.test_only:
    manifest = ET.parse(build/'AndroidManifest.xml')
    source_package = manifest.getroot().get('package', '')
    if source_package != 'org.ew4.rebuild' and not source_package.startswith('org.ew4.rebuild.art'):
        raise ValueError('Source must be the independent app or its explicit artwork QA variant')
    manifest.getroot().set('package', qa_package)
    manifest.write(out/'qa.xml', encoding='utf-8', xml_declaration=True)
    drawables = build/'settlement-res.zip'
    resource_args = ['-R',drawables,'--auto-add-overlay'] if drawables.is_file() else []
    run('qa-link',[bt/'aapt2.exe','link',*resource_args,'-o',out/'qa-base.apk','--manifest',out/'qa.xml','-I',android])
    run('qa-identity',[bt/'aapt2.exe','dump','badging',out/'qa-base.apk'])
    assert "package: name='"+qa_package+"'" in (out/'qa-identity.log').read_text(), 'QA package identity differs'
    with zipfile.ZipFile(build/'ew4-independent-dev.apk') as source,zipfile.ZipFile(out/'qa-base.apk','a') as target:
        for entry in source.infolist():
            if entry.filename.startswith('assets/') or entry.filename.endswith(('.so','.dex')):target.writestr(entry,source.read(entry))
    sign('qa')
    with zipfile.ZipFile(build/'ew4-independent-dev.apk') as source,zipfile.ZipFile(out/'qa.apk') as qa:
        names=[name for name in source.namelist() if name.startswith(('assets/','res/')) or name.endswith(('.so','.dex'))]
        assert all(source.read(name)==qa.read(name) for name in names)
        if 'resources.arsc' in source.namelist():
            table = source.read('resources.arsc')
            probe_table = qa.read('resources.arsc')
            if probe_table != table:
                # Android stores the owning package in a 128-character UTF-16 field.
                source_owner = source_package.encode('utf-16le').ljust(256, b'\0')
                probe_owner = qa_package.encode('utf-16le').ljust(256, b'\0')
                assert probe_table.count(probe_owner) == 1
                assert probe_table.replace(probe_owner, source_owner, 1) == table, 'Resource IDs or paths differ'
(out/'classes').mkdir();(out/'dex').mkdir()
test_class='ProductGrantProbe' if args.product_grants else 'UnitFrameProbe' if args.unit_frames else 'UiPlaythroughProbe' if args.ui_driver else 'AiRoundProbe'
sources=[root/(test_class+'.java')] if args.ui_driver or args.product_grants or args.unit_frames else [root/'AiRoundProbe.java',root/'SnapshotChecks.java']
run('javac',['javac','--release','8','-encoding','UTF-8','-classpath',str(android)+';'+str(build/'classes.jar'),'-d',out/'classes',*sources])
run('jar',['jar','--create','--file',out/'test.jar','-C',out/'classes','.'])
run('dex',['java','-cp',bt/'lib/d8.jar','com.android.tools.r8.D8','--min-api','26','--lib',android,'--classpath',build/'classes.jar','--output',out/'dex',out/'test.jar'])
(out/'test.xml').write_text(f'''<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="{qa_package}.tests"><uses-sdk android:minSdkVersion="26" android:targetSdkVersion="36"/><application android:debuggable="true"/><instrumentation android:name="org.ew4.rebuild.{test_class}" android:targetPackage="{qa_package}"/></manifest>''')
run('test-link',[bt/'aapt2.exe','link','-o',out/'test-base.apk','--manifest',out/'test.xml','-I',android])
with zipfile.ZipFile(out/'test-base.apk','a',zipfile.ZIP_DEFLATED) as target:target.write(out/'dex/classes.dex','classes.dex')
sign('test')
identity={'source_apk_sha256':hashlib.sha256((build/'ew4-independent-dev.apk').read_bytes()).hexdigest(),
          'instrumentation':test_class,'test_only':args.test_only,
          'target_package':qa_package,
          'test_apk_sha256':hashlib.sha256((out/'test.apk').read_bytes()).hexdigest()}
if not args.test_only:
    identity.update(qa_apk_sha256=hashlib.sha256((out/'qa.apk').read_bytes()).hexdigest(),
                    unchanged_executable_and_asset_entries=len(names),same_complete_payload=True)
(out/'identity.json').write_text(json.dumps(identity,indent=2))
print('Built '+test_class+'; '+('installed QA app identity must be checked separately.' if args.test_only else 'exact-payload QA app included.'))
