"""Apply counters and one explicit research-only budget switch to a clean scratch copy."""
from pathlib import Path
import sys

root = Path(sys.argv[1]) / "src"
sys.path.insert(0, str(Path(__file__).resolve().parent))
from make145 import edit

header = """#pragma once
#include <array>
namespace meters241 {
inline thread_local std::array<long long, 8> graph{};
inline thread_local int finish{};
}
"""
with (root / "meters241.hpp").open("x", encoding="utf8", newline="\n") as out:
    out.write(header)
inc = '#include "meters241.hpp"\n'
reach = root / "rules/theater_reachability.hpp"
s = reach.read_text(encoding="utf8")
for j, target in enumerate(("virtual_routes_.try_emplace(key);",
                             "routes_.try_emplace({source, target, horizon, mode});")):
    s = edit(s, target, target + f"\n        ++meters241::graph[{2*j}]; meters241::graph[{2*j+1}] += fresh;")
for j, target in enumerate(("virtual_searches_.try_emplace(skey);", "searches_.try_emplace({source, horizon});")):
    s = edit(s, target, target + f"\n        meters241::graph[{4+j}] += inserted;")
s = edit(s, "const auto &cell = board_.tiles[static_cast<std::size_t>(v)];",
         "++meters241::graph[6];\n                        const auto &cell = board_.tiles[static_cast<std::size_t>(v)];")
s = edit(s, "            return leg;", "            meters241::graph[7] += static_cast<long long>(leg.size());\n            return leg;")
reach.write_text(inc + s, encoding="utf8", newline="\n")
panel = root / "search/panel_search.hpp"
q = panel.read_text(encoding="utf8")
q = edit(q, "mode == 1 && config.finish_started ? limit : budget;",
         "mode == 1 && config.finish_started ? std::max(limit, meters241::finish) : budget;")
panel.write_text(inc + q, encoding="utf8", newline="\n")
