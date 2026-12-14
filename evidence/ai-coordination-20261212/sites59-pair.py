"""Generate two local translation units for the scoped production comparison."""
from pathlib import Path
import sys
import subprocess

base = Path(sys.argv[1])
for arm, ref in (("prior", "2cd995ae2316976ad10c5515a06770ffdd760124"), ("next", sys.argv[2])):
    path = "src/rules/ai_production_plan.cpp"
    body = Path(path).read_bytes() if ref == "work" else subprocess.check_output(["git", "show", ref + ":" + path])
    with (base / (arm + "59.cpp")).open("xb") as dst:
        dst.write(("#define plan_ai_production choose_" + arm + "\n" +
                   "#define plan_ai_production_category category_" + arm + "\n").encode())
        dst.write(body)
