"""One-factor shadow interventions on original 96-node inputs. No production scheduler edits."""
from pathlib import Path
from make145 import edit


def build(base, source, folder, full):
    folder.mkdir(parents=True)
    root = base/"src/search"
    panel = (root/"panel_search.hpp").read_text(encoding="utf8")
    tree = (root/"bounded_search.hpp").read_text(encoding="utf8")
    body = (source/"build/search145.cpp").read_text(encoding="utf8")
    if full:
        # Measure both extensions alongside the other five under a single
        # common panel. Different method, never merged into the tree.
        panel = edit(panel, "    if (k1 >= 2) {", """    if (k1 >= 2) {
        if (k1 != N) throw std::logic_error("not a full screen");""")
        panel = edit(panel, "const int k1 = panel_cut", "const int k1 = std::max(N, panel_cut")
        panel = edit(panel, "rem_after_s1 / 6, config.probe_index);",
                     "rem_after_s1 / 6, config.probe_index));")
        panel = edit(panel,"finalists.assign(s2_pool.begin(), s2_pool.begin() + k2);",
                     "finalists.assign(s2_pool.begin(), s2_pool.begin() + std::max(k2, int(s2_pool.size())));")
        at = "        tx.stage = limits.staged;"
        body = edit(body, at, """        limits.staged = true;
        limits.screen_mode = 1;
""" + at)
    else:
        # Tree: exchange the relative order of the two widened suggestions,
        # holding admission times and all canonical proposals fixed.
        at = "        std::sort(split, legal.end(), less);"
        tree = edit(tree, at, at + """
        std::reverse(split, legal.end());""")
        # Staged: challenge the cut without dropping a qualified finalist.
        at = "        finalists.assign(s2_pool.begin(), s2_pool.begin() + k2);"
        panel = edit(panel, at, at + """
        const int first = s1_pool.front();
        if (std::find(s2_pool.begin(), s2_pool.end(), first) == s2_pool.end() ||
            std::find(finalists.begin(), finalists.end(), first) != finalists.end())
            throw std::logic_error("not a second cut");
        finalists.push_back(first);""")
    body = edit(body, '#include "search/bounded_search.hpp"', '#include "bounded_search.hpp"')
    for name, text in [("bounded_search.hpp",tree),("panel_search.hpp",panel),("shadow.cpp",body)]:
        with (folder/name).open("x",encoding="utf8",newline="\n") as f:
            f.write(text)
