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
reason="""            const auto absence = [&](int src) {
                if (src<0 || link_to<0) return 1;
                return reach_cache.beyond_march_radius(src,link_to)?2:0;
            };
            const int one=absence(sec->lead_own_tile);
            const int two=calibrated?absence(sec->land_lead_tile):1;
            if (active && one && two && resolve_own_actor(*sec,link_to).eta<99)
                throw std::logic_error("Excluded a viable route");
            auto& log=link173::out;
            log<<link173::stamp<<' '<<++link173::sequence<<' '<<sec_id<<' '<<active
                <<' '<<sec->own_strength<<' '<<sec->enemy_strength<<' '<<funded
                <<' '<<one<<' '<<two<<' '<<nodes_evaluated<<' '<<config.max_node_budget
                <<' '<<(alternatives!=nullptr)<<'\\n';
            if (!log) throw std::runtime_error("log");
"""
body='#include "log173.hpp"\n'+src[:a]+guard+reason+bill+"\n            if (active && !funded) return;\n"+edit(src[b:],target+"\n","")
out.mkdir(parents=True)
with (out/"observe.cpp").open("x",encoding="utf8",newline="\n") as h:
    h.write(body)
