"""Instrument the archived decision's own supply query only.
Preserve early-return cost for the actual selection. Inspect completed labels
on an independent copy of the query, never grant a different order here.
"""

from pathlib import Path
import sys

root, dest = map(Path, sys.argv[1:])
s = (root / "src/rules/theater_joint_intel.cpp").read_text("utf8")


def sub(x, y):
    global s
    assert s.count(x) == 1
    s = s.replace(x, y)


s = "#include <iostream>\nnamespace probe229{extern std::string name;}\n" + s
sub(
    "            // Collect working own",
    r"""            std::cerr<<probe229::name<<"\tland\t"<<s<<'\t'<<iso_tile<<'\n';
            // Collect working own""",
)
sub(
    "            if (candidate_hubs.empty()) continue;",
    r"""            std::cerr<<probe229::name<<"\thubs\t"<<s<<'\t'<<iso_tile<<'\t'<<candidate_hubs.size()<<'\n';
            if (candidate_hubs.empty()) continue;""",
)
sub(
    "            if (candidates.empty()) continue;",
    r"""            std::cerr<<probe229::name<<"\toptions\t"<<s<<'\t'<<iso_tile<<'\t'<<candidates.size()<<'\n';
            if (candidates.empty()) continue;""",
)
sub("auto restored_supply_cost = [&](int clear_tile)", "auto previous = [&](int clear_tile,bool first)")
sub("if (nxt == iso_tile) return next_cost;", "if (first && nxt == iso_tile) return next_cost;")
sub(
    "            // Only nominate a visible hostile tile",
    r"""            auto restored_supply_cost=[&](int tile) {
                const int old=previous(tile,true), full=previous(tile,false);
                std::cerr<<probe229::name<<"\tcost\t"<<s<<'\t'<<iso_tile<<'\t'<<tile<<'\t'<<old<<'\t'<<full<<'\n';
                return old;
            };
            // Only nominate a visible hostile tile""",
)
dest.open("x", encoding="utf8", newline="\n").write(s)
