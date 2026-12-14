"""Small research-file helpers, independent of the application."""
import hashlib
import json
from pathlib import Path
import tempfile


def atomic_json(path: Path, data) -> None:
    """Leave the last complete checkpoint intact if serialization or replacement fails."""
    text = json.dumps(data, indent=2, allow_nan=False)
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(mode="w", dir=path.parent, prefix=path.name + ".",
                                     delete=False, encoding="utf8", newline="\n") as f:
        f.write(text)
    Path(f.name).replace(path)


def file_sha256(path):
    h = hashlib.sha256()
    with Path(path).open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def fingerprint(data):
    """Digest JSON values independent of object key order, preserving sequence order."""
    payload = json.dumps(data, allow_nan=False, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(payload.encode("utf8")).hexdigest()


def verified_run(folder, request, outputs, produce, validate):
    """Only run in a fresh destination. Reuse requires the same inputs and complete, intact outputs.

    The adapter checks its authoritative completion and semantic identity before publication.
    A partial, legacy or mismatched directory is left untouched. Callers never execute data from it.
    """
    folder = Path(folder)
    receipt = folder / "run-complete.json"
    names = tuple(outputs)
    if not names or len(set(names)) != len(names) or any(
            not name or Path(name).name != name or name == receipt.name for name in names):
        raise ValueError("expected distinct local output names")
    snapshot = fingerprint(request)

    def inventory():
        values = {}
        for name in names:
            path = folder / name
            if path.is_symlink() or not path.is_file() or path.stat().st_size == 0:
                raise ValueError(f"missing or empty output {name}")
            values[name] = file_sha256(path)
        return values

    if folder.is_symlink():
        raise ValueError("invalid run destination")
    if folder.exists():
        if receipt.is_symlink() or not receipt.is_file():
            raise ValueError("existing output is incomplete or lacks a verified run receipt")
        stored = json.loads(receipt.read_text(encoding="utf8"))
        if (not isinstance(stored, dict) or stored.get("version") != 1
                or stored.get("identity") != snapshot or fingerprint(stored.get("request")) != snapshot):
            raise ValueError("different experiment inputs")
        if stored.get("outputs") != inventory():
            raise ValueError("recorded outputs changed")
        validate(folder)
        return False

    produce(folder)
    if not folder.is_dir() or folder.is_symlink() or receipt.exists():
        raise ValueError("invalid newly produced run")
    validate(folder)
    if fingerprint(request) != snapshot:
        raise ValueError("inputs changed during evaluation")
    atomic_json(receipt, dict(version=1, identity=snapshot, request=request, outputs=inventory()))
    return True


def seeded_case(series, index, roles, offset=0):
    """A stable role rotation and independent 32-bit seed for a named sequence."""
    if not isinstance(series, str) or not series or any(type(n) is not int for n in (index, roles, offset)):
        raise ValueError("bad experiment series")
    if index < 0 or roles <= 0:
        raise ValueError("invalid index or role count")
    digest = hashlib.sha256(f"{series}/{index}".encode()).digest()
    return (index + offset) % roles, int.from_bytes(digest[:4], "big")
