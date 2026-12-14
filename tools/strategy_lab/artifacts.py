"""Small research-file helpers, independent of the application."""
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
