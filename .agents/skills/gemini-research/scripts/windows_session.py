"""Windows process containment, isolated account profile and Google CLI discovery."""
from __future__ import annotations

import ctypes
import os
import hashlib
import shutil
import subprocess
import time
import urllib.parse
import urllib.request
import uuid
from concurrent.futures import ThreadPoolExecutor, TimeoutError
from contextlib import contextmanager
from ctypes import wintypes as win
from pathlib import Path

from review import LAB, PROFILE, ROOT, Fault, canonical, check_path, check_root, require

POINTER = ctypes.c_size_t


class BasicLimits(ctypes.Structure):
    _fields_ = [("process_time", ctypes.c_longlong), ("job_time", ctypes.c_longlong),
                ("flags", win.DWORD), ("min_ws", POINTER), ("max_ws", POINTER),
                ("limit", win.DWORD), ("affinity", POINTER),
                ("priority", win.DWORD), ("scheduling", win.DWORD)]


class JobLimits(ctypes.Structure):
    _fields_ = [("basic", BasicLimits), ("io", ctypes.c_ulonglong * 6),
                ("memory", POINTER * 4)]


@contextmanager
def contained(argv, work, env):
    # No inherited parent job is killed. The new, unnamed job belongs to this
    # invocation alone. No question is written before the process is attached.
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateJobObjectW.argtypes = [win.LPVOID, win.LPCWSTR]
    k32.CreateJobObjectW.restype = win.HANDLE
    k32.SetInformationJobObject.argtypes = [win.HANDLE, ctypes.c_int, win.LPVOID, win.DWORD]
    k32.AssignProcessToJobObject.argtypes = [win.HANDLE, win.HANDLE]
    k32.CloseHandle.argtypes = [win.HANDLE]
    job = k32.CreateJobObjectW(None, None)
    require(job, "job_unavailable")
    proc = None
    try:
        limits = JobLimits()
        limits.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        require(k32.SetInformationJobObject(job, 9, ctypes.byref(limits), ctypes.sizeof(limits)),
                "job_unavailable")
        proc = subprocess.Popen(argv, cwd=work, env=env, bufsize=-1, shell=False,
                                creationflags=subprocess.CREATE_NO_WINDOW,
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        require(k32.AssignProcessToJobObject(job, int(proc._handle)), "job_unavailable")
        yield proc
    finally:
        k32.CloseHandle(job)
        if proc is not None:
            if proc.poll() is None:
                proc.kill()
            proc.wait(timeout=5)
            for pipe in (proc.stdin, proc.stdout, proc.stderr):
                try:
                    pipe.close()
                except (BrokenPipeError, OSError):
                    pass


def local_proxy():
    proxies = urllib.request.getproxies()
    for scheme in ("https", "http"):
        raw = proxies.get(scheme)
        if not raw:
            continue
        parts = urllib.parse.urlsplit(raw)
        if (parts.scheme in {"http", "https"} and parts.hostname in {"localhost", "127.0.0.1", "::1"}
                and not (parts.username or parts.password or parts.query or parts.fragment)
                and parts.path in {"", "/"} and parts.port):
            return f"{parts.scheme}://{parts.netloc}"
    return None


def isolated_env(home):
    system = Path(os.environ["SystemRoot"])
    env = {key: os.environ[key] for key in (
        "SYSTEMROOT", "SYSTEMDRIVE", "WINDIR", "OS", "PROCESSOR_ARCHITECTURE",
        "PROGRAMFILES", "PROGRAMFILES(X86)", "PROGRAMDATA", "NUMBER_OF_PROCESSORS"
    ) if key in os.environ}
    for sub in ("AppData/Local", "AppData/Roaming", "temp"):
        (home / sub).mkdir(parents=True)
    env.update(USERPROFILE=str(home), HOME=str(home), HOMEDRIVE=home.drive,
               HOMEPATH=str(home)[len(home.drive):], LOCALAPPDATA=str(home / "AppData/Local"),
               APPDATA=str(home / "AppData/Roaming"), TEMP=str(home / "temp"), TMP=str(home / "temp"),
               PATH=f"{system / 'System32'};{system}", COMSPEC=str(system / "System32/cmd.exe"),
               NO_COLOR="1", NO_PROXY="localhost,127.0.0.1,::1")
    proxy = local_proxy()
    if proxy:
        env.update(HTTP_PROXY=proxy, HTTPS_PROXY=proxy)
    return env


def resolve_cli():
    found = shutil.which("agy.exe")
    choices = [Path.home() / ".gemini/bin/agy.exe",
               Path(os.environ["LOCALAPPDATA"]) / "agy/bin/agy.exe"]
    if found:
        choices.append(Path(found))
    for cli in choices:
        if cli.is_file():
            return cli.resolve(strict=True)
    raise Fault("agy_missing")


def classify(data):
    text = data.lower()
    if any(b in text for b in (b"quota", b"429", b"resource_exhausted", b"rate limit")):
        return "quota"
    if any(b in text for b in (b"oauth", b"unauthenticated", b"sign in", b"login", b"401")):
        return "auth"
    if any(b in text for b in (b"timeout", b"deadline", b"timed out")):
        return "timeout"
    if any(b in text for b in (b"connection", b"dial tcp", b"certificate", b"network", b"proxy")):
        return "network"
    if b"model" in text and (b"unavailable" in text or b"not found" in text):
        return "unavailable_model"
    if b"permission" in text or b"403" in text:
        return "permission"
    return "cli_error"


def stderr_sample(pipe):
    result = bytearray()
    while part := pipe.read(8192):
        if len(result) < 65536:
            result.extend(part)
    return bytes(result)


def plain(proc):
    proc.stdin.close()
    out = proc.stdout.read(1024 * 1024 + 1)
    require(len(out) <= 1024 * 1024, "oversize_output")
    return out


def tree_id(lab):
    h = hashlib.sha256()
    packages = lab / "node_modules"
    check_path(packages)
    for folder, dirs, names in os.walk(packages):
        base = Path(folder)
        dirs.sort()
        for child in dirs:
            check_path(base / child)
        for name in sorted(names):
            f = base / name
            if f == packages / ".package-lock.json":
                continue
            check_path(f, file=True)
            h.update(f.relative_to(packages).as_posix().encode() + b"\0")
            h.update(hashlib.sha256(f.read_bytes()).digest())
    return h.hexdigest()


def validate_lab(lab):
    for name in ("lab.cjs", "package.json", "package-lock.json"):
        original = (Path(__file__).parent / "lab" / name).read_bytes().replace(b"\r\n", b"\n")
        check_path(lab / name, file=True)
        require(original == (lab / name).read_bytes().replace(b"\r\n", b"\n"), "lab_mismatch")
    require((lab / "node_modules/quickjs-emscripten-core").is_dir(), "lab_missing")
    require(tree_id(lab) == "f68bd2b45aa431b77108023e7c042d957495b80d780a9143ca7f81e8ed641307",
            "lab_mismatch")


class Session:
    def __init__(self, seconds):
        self.start = time.monotonic()
        self.deadline = self.start + seconds
        require(os.name == "nt", "windows_required")
        check_root()
        check_path(ROOT)
        require(shutil.disk_usage(ROOT).free > 25 * 1024**3, "low_disk")
        self.path = ROOT / "runs" / uuid.uuid4().hex
        self.path.parent.mkdir(exist_ok=True)
        check_path(self.path.parent)
        for folder in (self.path.parent, ROOT, *ROOT.parents):
            for name in ("AGENTS.md", "GEMINI.md", ".agents", ".gemini", ".git", ".env"):
                require(not os.path.lexists(folder / name), "inherited_configuration")
        self.work = self.path / "work"
        self.home = self.path / "profile"
        self.work.mkdir(parents=True)
        self.env = isolated_env(self.home)
        self.cli = resolve_cli()
        self.identity = None

    def remaining(self):
        left = self.deadline - time.monotonic()
        require(left > 0, "timeout")
        return left

    def call(self, args, *, reader=plain, executable=None, extra=None, cap=35):
        argv = [executable or self.cli, *args]
        if not executable:
            require(self.identity == self.stamp(), "binary_changed")
        limit = min(self.deadline, time.monotonic() + cap)
        self.remaining()
        with ThreadPoolExecutor(max_workers=2) as pool:
            with contained(argv, self.work, self.env | (extra or {})) as proc:
                err = pool.submit(stderr_sample, proc.stderr)
                task = pool.submit(reader, proc)
                try:
                    data = task.result(timeout=max(0, limit - time.monotonic()))
                    status = proc.wait(timeout=max(0, limit - time.monotonic()))
                    diagnostic = err.result(timeout=max(0, limit - time.monotonic()))
                    if status:
                        raise Fault(classify(diagnostic + (data if isinstance(data, bytes) else b"")))
                    return data
                except (subprocess.TimeoutExpired, TimeoutError):
                    raise Fault("timeout") from None
                except Fault as exc:
                    if str(exc) == "no_result" and err.done():
                        raise Fault(classify(err.result())) from None
                    raise

    def stamp(self):
        st = self.cli.stat()
        return st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns

    def trusted_google(self):
        # File name never becomes PowerShell code. Refuse unsigned lookalikes.
        shell = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
        cmd = ("$ErrorActionPreference='Stop';$s=Get-AuthenticodeSignature -LiteralPath $env:CHECK_AGY;"
               "if($s.Status -eq 'Valid' -and "
               "$s.SignerCertificate.GetNameInfo('SimpleName',$false) -eq 'Google LLC'){"
               "[Console]::Write('VALID')}")
        before = self.stamp()
        result = self.call(["-NoLogo", "-NoProfile", "-NonInteractive", "-Command", cmd],
                           executable=shell, extra={"CHECK_AGY": str(self.cli)})
        require(result == b"VALID" and self.stamp() == before, "untrusted_cli")
        self.identity = before

    def dispose_profile(self):
        # Only the new run's disposable CLI state. Retain notebook and receipts.
        try:
            check_path(self.home)
            base = (ROOT / "runs").resolve(strict=True)
            require(self.home.resolve(strict=True) == base / self.path.name / "profile"
                    and len(self.path.name) == 32 and self.path.name.isalnum(), "unsafe_path")
            shutil.rmtree(self.home)
            return True
        except (OSError, Fault):
            return False

    def attach_lab(self):
        node = shutil.which("node.exe")
        require(node, "node_missing")
        validate_lab(LAB)
        config = self.home / ".gemini/config"
        (config / "agents").mkdir(parents=True, exist_ok=True)
        (config / "agents/math-review.md").write_text(PROFILE, encoding="utf-8", newline="\n")
        args = ["--permission", "--no-addons", f"--allow-fs-read={LAB}",
                f"--allow-fs-read={self.work}", f"--allow-fs-write={self.work}",
                str(LAB / "lab.cjs"), str(self.work)]
        server = {"mcpServers": {"mathlab": {"command": node, "args": args,
                                             "enabledTools": ["compute"], "timeoutSeconds": 10,
                                             "tools": {"compute": {"eager": True, "background": "off"}}}}}
        (config / "mcp_config.json").write_text(canonical(server), encoding="utf-8")
