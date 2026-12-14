"""Install only the pinned, local WebAssembly calculator. No model request."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parent))
from review import LAB, ROOT, ROOT_FILE, Fault, check_path, check_root, require
from windows_session import isolated_env, validate_lab


def bootstrap():
    require(os.name == "nt", "windows_required")
    check_root()
    ROOT.mkdir(exist_ok=True)
    check_path(ROOT)
    require(shutil.disk_usage(ROOT).free > 25 * 1024**3, "low_disk")
    (ROOT / "approved").mkdir(exist_ok=True)
    check_path(ROOT / "approved")
    if not ROOT_FILE.exists():
        with ROOT_FILE.open("x", encoding="utf-8") as f:
            f.write(str(ROOT) + "\n")
    if LAB.exists():
        validate_lab(LAB)
        return "ready"
    node = shutil.which("node.exe")
    require(node, "node_missing")
    npm = Path(node).parent / "node_modules/npm/bin/npm-cli.js"
    check_path(npm, file=True)
    stage = ROOT / ("install-" + uuid.uuid4().hex)
    stage.mkdir()
    dest = stage / "runtime"
    dest.mkdir()
    for name in ("lab.cjs", "package.json", "package-lock.json"):
        shutil.copyfile(Path(__file__).parent / "lab" / name, dest / name)
    env = isolated_env(stage / "profile")
    env.update(NPM_CONFIG_CACHE=str(stage / "cache"), NPM_CONFIG_UPDATE_NOTIFIER="false",
               NPM_CONFIG_GLOBALCONFIG=str(stage / "empty-global.npmrc"),
               NPM_CONFIG_USERCONFIG=str(stage / "empty.npmrc"))
    p = subprocess.run([node, npm, "ci", "--ignore-scripts", "--no-fund", "--no-audit",
                        "--registry=https://registry.npmjs.org", "--fetch-retries=1"],
                       cwd=dest, env=env, input=b"", capture_output=True, timeout=120,
                       creationflags=subprocess.CREATE_NO_WINDOW)
    require(p.returncode == 0, "pinned_install_failed")
    validate_lab(dest)
    require(dest.resolve().parent == stage.resolve() and stage.resolve().parent == ROOT.resolve()
            and LAB.resolve().parent == ROOT.resolve() and not LAB.exists(), "unsafe_path")
    dest.rename(LAB)
    return "installed"


if __name__ == "__main__":
    try:
        print(json.dumps({"ok": True, "lab": bootstrap()}))
    except (OSError, Fault, subprocess.SubprocessError) as exc:
        print(json.dumps({"ok": False, "error": str(exc) if isinstance(exc, Fault) else "setup_failed"}))
        sys.exit(1)
