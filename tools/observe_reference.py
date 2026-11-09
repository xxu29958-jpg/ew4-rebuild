"""Observe the frozen original in the dedicated emulator. Never selects a phone.

Requires an explicitly started Frida 17.15.3 server and the local port forward
described in docs/COMBAT-EVIDENCE.md. This is an optional research tool, not a
build dependency or part of the independent game.
"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import threading
import time

import frida

SERIAL = "emulator-5582"
AVD = "EW4M0_20261110"
BASE_SHA256 = "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--damage-inputs", action="store_true",
                        help="Observe damage inputs at function boundaries; omit broad entry counts")
    args = parser.parse_args()

    def adb(*arguments):
        return subprocess.check_output([str(args.adb), "-s", SERIAL, *arguments],
                                       stdin=subprocess.DEVNULL, text=True, timeout=20).strip()

    if frida.__version__ != "17.15.3":
        raise RuntimeError("This observer was qualified with Frida 17.15.3 only")
    if adb("emu", "avd", "name").splitlines()[0] != AVD:
        raise RuntimeError("Wrong AVD; observer was not attached")
    paths = [line.removeprefix("package:") for line in adb("shell", "pm", "path", "com.easytech.ew4").splitlines()]
    bases = [path for path in paths if path.endswith("/base.apk")]
    if len(bases) != 1:
        raise RuntimeError("Expected exactly one original base APK")
    if adb("shell", "sha256sum", bases[0]).split()[0] != BASE_SHA256:
        raise RuntimeError("Installed APK differs from the frozen original; observer was not attached")
    expected_forward = f"{SERIAL} tcp:27052 tcp:27052"
    if expected_forward not in adb("forward", "--list").splitlines():
        raise RuntimeError("Expected dedicated emulator port forwarding is absent")
    pid = int(adb("shell", "pidof", "com.easytech.ew4"))
    script_path = Path(__file__).with_suffix(".js")
    offsets_path = script_path.with_name("observe_reference_offsets.json")
    offsets = json.loads(offsets_path.read_text(encoding="utf-8"))
    if args.damage_inputs:
        offsets = []
    script_text = "const OBSERVER_OFFSETS = " + json.dumps(offsets) + ";\n" + script_path.read_text(encoding="utf-8")
    if args.damage_inputs:
        # Preserve the exact expanded JS bytes used by the qualified recording.
        script_text += script_path.with_name("observe_damage_inputs.js").read_text(encoding="utf-8") + "\n"
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("x", encoding="utf-8", newline="\n") as output:
        output_lock = threading.Lock()

        def record(message, data=None):
            with output_lock:
                output.write(json.dumps({"hostTime": time.time(), "message": message}) + "\n")
                output.flush()
            if message.get("type") == "error":
                print("PROBE ERROR:", message, flush=True)
            elif message.get("payload", {}).get("kind") == "ready":
                print("READY:", message["payload"], flush=True)

        record({"kind": "provenance", "pid": pid, "fridaVersion": frida.__version__,
                "baseSha256": BASE_SHA256,
                "harnessSha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                "scriptSha256": hashlib.sha256(script_text.encode()).hexdigest(),
                "scope": "Instrumented original in isolated AVD; entry/return/memory observations; no argument/result/state replacement"})
        cancellation = frida.Cancellable()
        timeout = threading.Timer(20, cancellation.cancel)
        session = None
        active = False
        script = None
        timeout.start()
        try:
            with cancellation:
                device = frida.get_device_manager().add_remote_device("127.0.0.1:27052")
                session = device.attach(pid)
                script = session.create_script(script_text)
                script.on("message", record)
                script.load()
            timeout.cancel()
            print("Commands: start <label>, stop, quit", flush=True)
            for line in sys.stdin:
                command = line.strip()
                if command.startswith("start "):
                    print(script.exports_sync.start(command[6:]), flush=True)
                    active = True
                elif command == "stop":
                    print(script.exports_sync.stop(), flush=True)
                    active = False
                elif command == "quit":
                    break
                else:
                    print("Unknown command", flush=True)
        finally:
            timeout.cancel()
            try:
                if active and script is not None and not script.is_destroyed:
                    print(script.exports_sync.stop(), flush=True)
            finally:
                if session is not None and not session.is_detached:
                    session.detach()
                print("Detached; log preserved at", args.output, flush=True)


if __name__ == "__main__":
    main()
