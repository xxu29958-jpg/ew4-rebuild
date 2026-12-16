"""Add only returned binding details to the existing country observer."""

from pathlib import Path
import sys
import subprocess

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable, "-I", "-B", "-S", here / "prepare212.py", out], check=True)
source = (out / "orders212.cpp").read_text("utf8")
needle = "        snapshot(b,*defs,t.country,true);"
if source.count(needle) != 1:
    raise RuntimeError("observer input changed")
extra = """        const auto& rx=w.anticipated_counter;
        row("X", w.binding_determinization, rx.kind, rx.target_sector, rx.estimated_pressure,
            rx.actor_unit_id, rx.from_tile, rx.to_tile, rx.eta_rounds, w.counteraction_kind,
            w.counter_unit_id, w.counter_eta_rounds, w.projected_cities_held_delta,
            w.projected_supply_delta, w.adversary_penalty, w.counter_mitigation_bonus,
            digest(w.execution_bindings), audit145::commitment(w));
"""
with (out / "orders218.cpp").open("x", encoding="utf8", newline="\n") as f:
    model = (here / "capture200.cpp").read_text("utf8")
    audit = (here / "dump145.hpp").read_text("utf8")
    counter = model[model.index("struct Record {") : model.index('#include "dump145.hpp"')]
    signature = audit[audit.index("static std::string commitment(") : audit.index("static void dump(")]
    declarations = "namespace audit145 {\nusing namespace ew4::rules;\n" + counter + signature + "}\n"
    source = source.replace("namespace {\n", declarations + "namespace {\n", 1)
    f.write("#include <bit>\n" + source.replace(needle, extra + needle))
