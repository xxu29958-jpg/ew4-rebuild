"""Drive a signed development build at a named checkpoint, through its production save reader."""
import hashlib
import re
import struct
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
from pathlib import Path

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
            return self.adb("shell","sha256sum",installed).decode().split()[0] if installed else ""
        if current()!=expected:
            self.adb("install","-r",apk,timeout=120)
            if current()!=expected: raise RuntimeError("Installed package differs from the signed candidate")
        return expected

    def private_copy(self, source, path):
        remote="/data/local/tmp/ew4-preview-"+str(time.time_ns())
        self.adb("push",source,remote)
        try:
            self.adb("shell","chmod","644",remote)
            self.adb("shell","run-as",PACKAGE,"cp",remote,path)
        finally:
            self.adb("shell","rm","-f",remote)

    def stage(self, checkpoint):
        slot="world1805-v3.btl-"+str(time.time_ns()//1000)
        root="files/independent-saves/"+slot
        self.adb("shell","run-as",PACKAGE,"mkdir","-p","files/independent-saves")
        self.adb("shell","run-as",PACKAGE,"mkdir",root)
        data=checkpoint.read_bytes()
        self.private_copy(checkpoint,root+"/slot-a.ew4save")
        if self.adb("shell","run-as",PACKAGE,"sha256sum",root+"/slot-a.ew4save").decode().split()[0]!=hashlib.sha256(data).hexdigest():
            raise RuntimeError("Device received a different checkpoint")
        return slot

    def show(self, slot, cold=False):
        if not re.fullmatch(r"world1805-v3\.btl-\d{1,20}",slot): raise ValueError("Invalid world slot")
        if cold: self.adb("shell","am","force-stop",PACKAGE)
        def last_render():
            logged=self.adb("logcat","-d","-v","threadtime","-s","EW4Preview:I").decode(errors="replace")
            return next((line for line in reversed(logged.splitlines()) if line.endswith("ready "+slot)), "")
        previous=last_render()
        self.adb("shell","run-as",PACKAGE,"mkdir","-p","cache")
        with tempfile.TemporaryDirectory() as temp:
            request=Path(temp)/"world-preview.slot"
            request.write_text(slot+"\n",encoding="ascii")
            self.private_copy(request,"cache/world-preview.slot")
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
        raw=self.adb("exec-out","uiautomator","dump","/dev/tty")
        start,end=raw.find(b"<?xml"),raw.find(b"</hierarchy>")
        if start<0 or end<start: raise RuntimeError("Android did not return the current view tree")
        nodes=ET.fromstring(raw[start:end+len(b"</hierarchy>")]).iter("node")
        return [(n.get("content-desc") or n.get("text") or "",n) for n in nodes if n.get("package")==PACKAGE]

    def control(self, prefix):
        controls=self.window()
        for label,n in controls:
            if label.startswith(prefix) and n.get("enabled")=="true": return label,n
        raise RuntimeError(f"Missing {prefix!r} in {[label for label,_ in controls if label][:22]}")

    def tap(self, prefix):
        label,node=self.control(prefix)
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
