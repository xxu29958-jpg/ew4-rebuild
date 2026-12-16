"""Generate a disposable C++20 mutation test beside no game data.
Usage: python -B -I -S faults229.py source-tree new-output-directory
Compile the generated run.cpp on its own.
"""

from pathlib import Path
import sys

home, dest = map(Path, sys.argv[1:])
header = (home / "src/algorithms/conditional_paths.hpp").read_text("utf8")
suite = (home / "tests/conditional_paths_test.cpp").read_text("utf8").split("int main()")[0]
faults = {
    "forget_equal_cost": ("arrived |= delta;", "arrived = delta;"),
    "one_label_for_everyone": ("if (!delta) continue;", "if (!delta || result.reached_[v]) continue;"),
    "cut_budget_edge": ("if (t.price.cost <= budget_ - c)", "if (t.price.cost < budget_ - c)"),
    "never_expire": ("open[caps_[i].vertex] &= ~caps_[i].band.conditions;", "(void)i;"),
    "last_requires_progress": ("last[t.id] |= starts &", "if (w != 0) last[t.id] |= starts &"),
    "treat_unknown_as_open": (
        "std::vector<Mask> open = allowed_;",
        "std::vector<Mask> open(vertices_, all_);",
    ),
    "drop_cost_zero": ("if (t.price.cost <= budget_)", "if (t.price.cost && t.price.cost <= budget_)"),
    "merge_edge_ids": ("return ids_++;", "return (ids_++)/2;"),
    "cross_condition": ("lanes & t.price.conditions);", "lanes);"),
    "publish_partial": (
        "if (levels > max_cells / static_cast<std::size_t>(vertices_)) return {};",
        "if (levels > max_cells / static_cast<std::size_t>(vertices_)) return Result(vertices_, count_, budget_, 0);",
    ),
}
dest.mkdir()
body = []


def write(name, content):
    with (dest / name).open("x", encoding="utf8", newline="\n") as f:
        f.write(content)


for i, (tag, (old, new)) in enumerate(faults.items()):
    if header.count(old) != 1:
        raise ValueError(old)
    head = header.replace(old, new).replace("ew4::algorithms", f"ew4::variant{i}")
    check = suite.replace("ew4::algorithms", f"ew4::variant{i}").replace(
        "namespace {", f"namespace sample{i} {{"
    )
    write(f"model{i}.hpp", head)
    write(f"case{i}.hpp", check.replace('"conditional_paths.hpp"', f'"model{i}.hpp"'))
    body.append(
        f"    try {{ sample{i}::closure(); sample{i}::interventions(); sample{i}::limits(); return {i + 1}; }}\n"
        f'    catch (const std::logic_error&) {{ std::cout << "{tag} rejected\\n"; }}\n'
    )
write(
    "run.cpp",
    "".join(f'#include "case{i}.hpp"\n' for i in range(len(body))) + "int main() {\n" + "".join(body) + "}\n",
)
