"""Build the reachability counters in a separate checkout. No budget switch."""
import sys
from pathlib import Path

base=Path(__file__).resolve().parent
script=(base/"meter241.py").read_text("utf8")
code=script[:script.index("panel = root / ")]
exec(compile(code,str(base/"meter241.py"),"exec"))
