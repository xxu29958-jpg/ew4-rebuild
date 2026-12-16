"""Build a temporary paired probe for the residual-budget investigation.
No change to active build tree. Copy the search headers and modify the
halving loop in the copy. Mode 1 admits fresh suffix panels without a
reservation. Mode 2 holds one credit per later producer. Mode 3 is
a deliberately too-tight subcap when free confirmation is required.
"""

from pathlib import Path
import sys
import shutil

if not __debug__:
    raise RuntimeError("assertions required")
src, probe, out = map(Path, sys.argv[1:4])
dest = out / "src/search"
shutil.copytree(src / "src/search", dest)
header = dest / "panel_search.hpp"
x = header.read_text("utf8")
a = "        auto run_ply4_draw_for_finalists = [&](int draw_idx) -> bool {"
b = "            if (config.reject_unresolved && draw_idx + 1 < stage2_draws) continue;"
assert x.count(a) == 1 and x.count(b) == 1
i, j = map(x.index, [a, b])
code = x[i:j]
pre, alias = code.split("                bool trunc = false;")
pre = pre.replace(a, "        bool suffix = false;\n" + a + "\n            int unseen = final_width;")
assert alias.count("final_limit") > 6
code = (
    pre
    + """                --unseen;
                const int protected_nodes = !suffix || ::policy222 == 1 || !unseen ? 0 :
                    unseen + (::policy222 == 3);
                const int cap222 = final_limit - protected_nodes;
                if (unseen < 0 || cap222 < cursor) throw std::logic_error("residual");
                bool trunc = false;"""
    + alias.replace("final_limit", "cap222")
)
x = x[:i] + code + x[j:]
old = """            while (upgraded_all_s2 && next_draw < 64 &&
                   (budget - trace.nodes_evaluated) >= final_width * 9) {"""
assert x.count(old) == 1
x = x.replace(
    old,
    """            while (upgraded_all_s2 && next_draw < 64) {
                if (budget - trace.nodes_evaluated < final_width * 9) {
                    if (!config.finish_started || mode != 1 || !config.reject_unresolved ||
                        final_limit - trace.nodes_evaluated < final_width + 1) break;
                    suffix = true;
                }""",
)
x = x.replace(
    "                if (!run_ply4_draw_for_finalists(next_draw)) break;",
    """                if (suffix) std::cout<<"TRY\\t"<<next_draw<<'\\t'<<final_width<<'\\t'<<budget<<'\\t'
                                    <<trace.nodes_evaluated<<'\\t'<<final_limit<<'\\n';
                if (!run_ply4_draw_for_finalists(next_draw)) break;""",
)
header.write_text("inline int policy222=0;\n" + x, encoding="utf8", newline="\n")
p = probe.read_text("utf8")
p = p.replace(
    "if (argc != 3) return 2;",
    """if (argc != 4) return 2;
    policy222=std::stoi(argv[3]);
    if(policy222<1||policy222>3)return 2;""",
)
p = p.replace("if (std::stoi(argv[2]) == 2) {", "if (std::stoi(argv[2]) >= 2) {")
raw = """            const auto t=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);"""
assert p.count(raw) == 1
p = p.replace(
    raw,
    """            auto selected=d;
            if (std::stoi(argv[2])==3) {
                auto& trial=selected.ai_ablation.operator_trial;
                trial.seat=seat;
                trial.override_operators=true;
                trial.mask=2;
                --n;
            }
            const auto t=evaluate_theater_joint_tree(g.position,selected,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);""",
)
with (out / "observe.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(p)
