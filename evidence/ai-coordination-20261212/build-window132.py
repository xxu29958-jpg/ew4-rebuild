"""Build an offline review from the published projections."""
from pathlib import Path
import json
import runpy
import sys

here = Path(__file__).resolve().parent
module = runpy.run_path(str(here / "verify-window132.py"))
data = {key: module["read"](key) for key in module["DIGESTS"]}
content = json.dumps(data, ensure_ascii=True, separators=(",", ":")).replace("<", r"\u003c")
template = (here / "window132.html.in").read_text(encoding="utf8")
if template.count("__DATA__") != 1:
    raise ValueError("missing data slot")
with Path(sys.argv[1]).open("x", encoding="utf8", newline="\n") as out:
    out.write(template.replace("__DATA__", content))
