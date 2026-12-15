"""Bounded sensitivity only. Drop the third finalist for one more aligned observation."""
from pathlib import Path
import sys

def build(repo,src,out):
    from make171 import build as inputs
    inputs(repo,src,out,"pair")
    panel=out/"panel_search.hpp"
    data=panel.read_text(encoding="utf8")
    begin=data.index("        if (!audit145::sink.armed || k2!=2")
    end=data.index("        std::sort(finalists.begin()",begin)
    panel.write_text(data[:begin]+'''        if (!audit145::sink.armed || k2!=3 || stage2_draws!=1 ||
            distinct!=int(s2_pool.size()) || s2_pool[1]!=config.probe_index ||
            s2_scores[s2_pool[1]]-s2_scores[s2_pool[2]]<=20)
            throw std::logic_error("wrong diagnostic family");
        finalists.resize(2);
'''+data[end:],encoding="utf8",newline="\n")


if __name__=="__main__":
    sys.path.insert(0,sys.argv[1])
    build(*map(Path,sys.argv[2:]))
