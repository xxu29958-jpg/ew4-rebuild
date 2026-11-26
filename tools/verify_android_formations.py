"""Exercise the actual installed battlefield painter. Supply its matching Android build and signing key."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]

def run(*args):
    proc = subprocess.run([str(arg) for arg in args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode:
        raise RuntimeError(proc.stderr.decode(errors="replace")+proc.stdout.decode(errors="replace"))
    return proc.stdout

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("build","keystore","output"):
        parser.add_argument("--"+key, required=True, type=Path)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--field-motion", action="store_true", help="Only compare a world formation in transit and at arrival")
    parser.add_argument("--sdk", type=Path, default=Path(os.environ.get("LOCALAPPDATA","."))/"Android/Sdk")
    args = parser.parse_args()
    adb = args.sdk/"platform-tools/adb.exe"
    bt = args.sdk/"build-tools/36.0.0"
    platform = args.sdk/"platforms/android-36/android.jar"
    src = ROOT/"android/qa/formations"
    def device(*command):
        return run(adb,"-s",args.serial,*command)
    pkg = "org.ew4.rebuild"
    target = device("shell","pm","path",pkg).decode().strip().split(":",1)[1]
    digest = hashlib.sha256((args.build/"ew4-independent-dev.apk").read_bytes()).hexdigest()
    if device("shell","sha256sum",target).decode().split()[0] != digest:
        raise ValueError("Installed target differs from the supplied APK")
    args.output.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="formation-qa-") as work:
        temp = Path(work)
        classes, dex = temp/"classes",temp/"dex"
        classes.mkdir(); dex.mkdir()
        run("javac","-encoding","UTF-8","--release","8","-cp",os.pathsep.join(map(str,(platform,args.build/"classes.jar"))),
            "-d",classes,src/"FormationProbe.java")
        jar = temp/"probe.jar"
        run("jar","cf",jar,"-C",classes,".")
        run("java","-cp",bt/"lib/d8.jar","com.android.tools.r8.D8","--lib",platform,"--classpath",args.build/"classes.jar",
            "--min-api","26","--output",dex,jar)
        unsigned = temp/"probe.apk"
        run(bt/"aapt2.exe","link","-o",unsigned,"-I",platform,"--manifest",src/"AndroidManifest.xml")
        with zipfile.ZipFile(unsigned,"a") as archive: archive.write(dex/"classes.dex","classes.dex")
        aligned = temp/"probe-aligned.apk"
        run(bt/"zipalign.exe","-f","-P","16","4",unsigned,aligned)
        signed = temp/"probe-signed.apk"
        run("java","-jar",bt/"lib/apksigner.jar","sign","--ks",args.keystore,"--ks-pass","pass:android",
            "--key-pass","pass:android","--out",signed,aligned)
        device("install","-r",signed)
        options=["-e","fieldMotion","true"] if args.field_motion else []
        result=device("shell","am","instrument","-w",*options,"org.ew4.rebuild.qa.formations/org.ew4.rebuild.FormationProbe")
        (args.output/"instrumentation.log").write_bytes(("target sha256 "+digest+"\n").encode()+result)
        if b"result=PASS" not in result or b"INSTRUMENTATION_CODE: -1" not in result:
            raise RuntimeError(result.decode(errors="replace"))
        for action in (("crossing",) if args.field_motion else ("ready","attack")):
            data=device("exec-out","run-as",pkg,"cat","cache/formation-proof/"+action+".png")
            if not data.startswith(b"\x89PNG\r\n\x1a\n"): raise ValueError("Invalid screenshot "+action)
            (args.output/(action+".png")).write_bytes(data)
        print(result.decode().strip())

if __name__ == "__main__":
    main()

