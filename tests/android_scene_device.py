"""Drive a signed development build at a named checkpoint, through its production save reader."""
import hashlib
import re
import struct
import subprocess
import time
import xml.etree.ElementTree as ET

PACKAGE = "org.ew4.rebuild"


class SceneDevice:
    def __init__(self, serial):
        self.serial = serial
        self.first_view = True
        if self.adb("emu", "avd", "name").decode().splitlines()[0].strip() != "EW4_delivery":
            raise RuntimeError("Select the isolated EW4_delivery AVD")

    def adb(self, *args, timeout=45):
        return subprocess.check_output(["adb", "-s", self.serial, *map(str,args)],timeout=timeout)

    def prepare(self, apk):
        expected=hashlib.sha256(apk.read_bytes()).hexdigest()
        def current():
            if ("package:"+PACKAGE) not in self.adb("shell","pm","list","packages",PACKAGE).decode().splitlines():
                return ""
            installed=self.adb("shell","pm","path",PACKAGE).decode().strip().removeprefix("package:")
            return self.adb("shell","sha256sum",installed,timeout=180).decode().split()[0] if installed else ""
        if current()!=expected:
            self.adb("install","-r",apk,timeout=120)
            if current()!=expected: raise RuntimeError("Installed package differs from the signed candidate")
        return expected

    def stage(self, checkpoint, scenario="world1805-v3.btl"):
        if scenario not in ("world1805-v3.btl", "world1805-theater.btl"):
            raise ValueError("Expected a versioned world scenario")
        slot=scenario+"-"+str(time.time_ns()//1000)
        root="files/independent-saves/"+slot
        bank=root+"/slot-a.ew4save"
        data=checkpoint.read_bytes()
        remote="/data/local/tmp/ew4-preview-"+slot
        self.adb("push",checkpoint,remote)
        copy=f"mkdir -p files/independent-saves && mkdir {root} && cp {remote} {bank} && sha256sum {bank}"
        command=f"trap 'rm -f {remote}' EXIT; chmod 644 {remote} && run-as {PACKAGE} sh -c '{copy}'"
        digest=self.adb("shell",command).decode().split()[0]
        if digest!=hashlib.sha256(data).hexdigest():
            raise RuntimeError("Device received a different checkpoint")
        return slot

    def show(self, slot, cold=False):
        if not re.fullmatch(r"world1805-(?:v3|theater)\.btl-\d{1,20}",slot): raise ValueError("Invalid world slot")
        if cold: self.adb("shell","am","force-stop",PACKAGE)
        def last_render():
            logged=self.adb("logcat","-d","-v","threadtime","-s","EW4Preview:I").decode(errors="replace")
            return next((line for line in reversed(logged.splitlines()) if line.endswith("ready "+slot)), "")
        previous=last_render()
        marker="cache/world-preview.slot"
        self.adb("shell","-T",f"run-as {PACKAGE} sh -c 'mkdir -p cache && echo {slot} > {marker}.tmp && mv {marker}.tmp {marker}'")
        # The first checkpoint owns its Activity and windows. An alert left
        # open by a previous play session can otherwise cover a new map.
        flags="0x10008000" if self.first_view else "0x20000000"
        self.first_view=False
        launch=self.adb("shell","am","start","-W","-f",flags,"-a",PACKAGE+".PREVIEW","-n",PACKAGE+"/.MainActivity")
        # The frame callback runs after native resume AND the map render.
        # Comparing actual records also covers a cold reopen of the same slot,
        # without guessing the device log's clock, time format or regex support.
        deadline=time.monotonic()+30
        while time.monotonic()<deadline:
            rendered=last_render()
            if rendered and rendered!=previous:return
            time.sleep(.25)
        log=self.adb("logcat","-d","-s","EW4Preview:I","EW4Rebuild:I","AndroidRuntime:E").decode(errors="replace")
        raise RuntimeError(f"Unopened preview {slot} after {launch!r}; recent native events: {log[-2400:]}")

    def window(self):
        # Window focus can change while accessibility attaches to a newly
        # opened dialog. Retry only an unavailable capture, never a game action.
        errors=[]
        for attempt in range(8):
            try:
                raw=self.adb("exec-out","uiautomator","dump","/dev/tty",timeout=120)
            except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as exc:
                errors.append(str(exc)[-400:])
                if attempt<7:time.sleep(1.0)
                continue
            start,end=raw.find(b"<?xml"),raw.find(b"</hierarchy>")
            if start>=0 and end>=start:
                nodes=ET.fromstring(raw[start:end+len(b"</hierarchy>")]).iter("node")
                return [(n.get("content-desc") or n.get("text") or "",n) for n in nodes if n.get("package")==PACKAGE]
            errors.append(raw[-400:].decode(errors="replace") or "<empty capture>")
            if attempt<7:time.sleep(1.0)
        raise RuntimeError(f"Android returned no complete view tree: {errors}")

    def control(self, prefix, controls=None):
        if controls is None: controls=self.window()
        for label,n in controls:
            if label.startswith(prefix) and n.get("enabled")=="true": return label,n
        raise RuntimeError(f"Missing {prefix!r} in {[label for label,_ in controls if label][:22]}")

    def tap(self, prefix, controls=None):
        label,node=self.control(prefix,controls)
        l,t,r,b=map(int,re.findall(r"-?\d+",node.get("bounds")))
        self.adb("shell","input","tap",(l+r)//2,(t+b)//2)
        return label

    def screenshot(self, destination):
        destination.write_bytes(self.adb("exec-out","screencap","-p"))

    def save(self,slot,path):
        folder="files/independent-saves/"+slot
        banks=self.adb("shell","run-as",PACKAGE,"ls",folder).decode().split()
        copies=[self.adb("exec-out","run-as",PACKAGE,"cat",folder+"/"+b) for b in banks if b in ("slot-a.ew4save","slot-b.ew4save")]
        path.write_bytes(max(copies,key=lambda data:struct.unpack_from("<Q",data,12)[0]))
