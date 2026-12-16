"""Instrument the fresh-slot control in a separate copy.
Only the local reservation is removed. All 96-node checks remain in force.
"""

from pathlib import Path
import shutil
import sys

if not __debug__:
    raise RuntimeError("assertions required")
src, old, dest = map(Path, sys.argv[1:4])
if src.resolve() in dest.resolve().parents:
    raise ValueError("use separate output")
shutil.copytree(src / "src/search", dest / "src/search")
path = dest / "src/search/panel_search.hpp"
code = path.read_text("utf8")
changes = [
    (
        "const int charge_limit = final_limit - (extension ? required(unseen) : 0);",
        "const int charge_limit = final_limit;",
    ),
    (
        "const int rc2 = static_cast<int>(rxs.size());\n                        if (!trunc) {",
        r"""const int rc2 = static_cast<int>(rxs.size());
                        if (query_at_limit && start_response==final_limit)
                            std::cout<<"ZERO\tR\t"<<draw_idx<<'\t'<<i<<'\t'<<cursor<<'\t'<<int(trunc)<<'\t'<<rc2<<'\n';
                        if (!trunc) {""",
    ),
    (
        "auto rxs = (cursor < final_limit || query_at_limit)",
        "const int start_response = cursor;\n                        auto rxs = (cursor < final_limit || query_at_limit)",
    ),
    (
        "auto best_c = model.best(*wrx, charge_limit, cursor, &trunc);",
        r"""const int start_counter = cursor;
                                auto best_c = model.best(*wrx, charge_limit, cursor, &trunc);
                                if (query_at_limit && start_counter==final_limit)
                                    std::cout<<"ZERO\tC\t"<<draw_idx<<'\t'<<i<<'\t'<<cursor<<'\t'<<int(trunc)<<"\t0\n";""",
    ),
    (
        "auto next = (cursor < final_limit || query_at_limit)",
        "const int start_next = cursor;\n                    auto next = (cursor < final_limit || query_at_limit)",
    ),
    (
        "rep_tot += static_cast<int>(next.size());",
        r"""if (query_at_limit && start_next==final_limit)
                        std::cout<<"ZERO\tF\t"<<draw_idx<<'\t'<<i<<'\t'<<cursor<<'\t'<<int(trunc)<<'\t'<<next.size()<<'\n';
                    rep_tot += static_cast<int>(next.size());""",
    ),
]
for a, b in changes:
    start = code.index("int unseen = final_width;")
    if code.count(a, start) != 1:
        raise ValueError(a)
    code = code[:start] + code[start:].replace(a, b)
path.write_text(code, encoding="utf8", newline="\n")
shutil.copyfile(old, dest / "observe.cpp")
