"""Get one missing score on the original column window via a second, explicitly diagnostic arm."""
from make145 import edit
from make169 import build

def suffix(repo,source,dest):
    build(repo, source, dest, False)
    p = dest / "panel_search.hpp"
    old = p.read_text(encoding="utf8")
    new = edit(old, "        finalists.push_back(first);",
               "        finalists.resize(1);\n        finalists.push_back(first);")
    p.write_text(new,encoding="utf8",newline="\n")
