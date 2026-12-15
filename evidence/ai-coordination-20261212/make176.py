"""Test independent sufficient exclusions before changing the charging boundary."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,sys.argv[1])
from make145 import edit

repo,out=map(Path,sys.argv[2:4])
src=subprocess.check_output(["git","-C",repo,"show",
     "3d1c10aee31e9c40fecb0c82b682f67bf36fdc0d:src/rules/theater_forward_model.cpp"]).decode("utf8")
a=src.index("            if (!search::charge_node",src.index("    auto eval_restore_link"))
b=src.index("            AbstractTheaterWorld w",a)
bill,rest=src[a:b].split("\n",1)
guard=rest[:rest.index("            // Keep the paid")]
target="                const int link_to = sec->interrupted_link_tile >= 0 ? sec->interrupted_link_tile : default_to;"
guard+=target[4:]+"\n"
proof="""            if (active) {
                const auto excluded = [&](int from) {
                    return from < 0 || link_to < 0 || reach_cache.beyond_march_radius(from, link_to);
                };
                if (excluded(sec->lead_own_tile) && (!calibrated || excluded(sec->land_lead_tile))) return;
            }
"""
for label in ("stock","range","joint"):
    before="            if (active && !funded) return;\n" if label!="range" else ""
    after="            if (active && !funded) return;\n" if label=="range" else ""
    data=src[:a]+guard+before+(proof if label!="stock" else "")+bill+"\n"+after+edit(src[b:],target+"\n","")
    with (out/(label+".cpp")).open("x",encoding="utf8",newline="\n") as f:
        f.write(data)
