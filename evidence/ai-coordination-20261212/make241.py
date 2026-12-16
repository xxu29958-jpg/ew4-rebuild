"""Extend the 145 observer in an isolated build. 3 keeps admission and opens only final comparisons."""
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from make145 import edit, install

src, out = map(Path, sys.argv[1:3])
base = Path(sys.argv[3]) if len(sys.argv) == 4 else here
install(src, base, out)


def write(name, code):
    (out / name).write_text(code, encoding="utf8", newline="\n")


hook = (base / "hook145.hpp").read_text(encoding="utf8")
hook = edit(hook, "v > 2", "v > 3")
hook = edit(hook, "return armed ? budget : generated;", "return armed && variant != 3 ? budget : generated;")
write("hook145.hpp", hook)
dump = (base / "dump145.hpp").read_text(encoding="utf8")
dump = edit(dump, r"    if (t.shared_from >= 0) os << '\t' << t.shared_from;",
            r"    os << '\t' << t.shared_from << '\t' << t.composed_leaves << '\t' << t.reused_steps;")
dump = edit(dump, r"    for (int i : v.keys) os << '\t' << i;",
            r"""    for (int i : v.keys) os << '\t' << i;
    os << '\t' << v.extension << '\t' << v.pending_layer;""")
write("dump145.hpp", dump)
probe = (out / "probe145.cpp").read_text(encoding="utf8")
probe = edit(probe, "if(argc!=5", "if(argc!=6")
probe = edit(probe, "const auto d=content", "auto d=content")
probe = edit(probe, "        Record prior,worlds,plans;", """        const int bits=std::stoi(argv[5]);
        if (bits!=0 && bits!=2 && bits!=3) throw std::logic_error("operator code");
        auto& op=d.ai_ablation.operator_trial;
        op={};
        if (bits!=3) {
            op.seat=seat;
            op.override_operators=true;
            op.mask=static_cast<unsigned>(bits);
        }
        Record prior,worlds,plans;""")
anchor = "        audit145::sink.start(budget,variant);"
probe = edit(probe, anchor, anchor + """
        meters241::graph={};
        meters241::finish=variant==3 ? budget : 0;""")
probe = edit(probe, "        audit145::sink.armed=false;", r"""        meters241::finish=0;
        audit145::sink.armed=false;
        const auto graph=meters241::graph;
        op={};""")
probe = edit(probe, "        audit145::dump(detail,key,t,g.position,seat);", r"""        audit145::dump(detail,key,t,g.position,seat);
        detail << "G";
        for (auto n:graph) detail << '\t' << n;
        detail << '\n';""")
write("probe145.cpp", '#include "meters241.hpp"\n' + probe)
