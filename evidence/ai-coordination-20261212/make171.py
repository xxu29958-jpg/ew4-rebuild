"""Temporary trials at 96 with the existing ordinary and optional scores."""
from pathlib import Path
import sys
from make145 import edit


def build(repo,source,target,mode):
    assert mode in ("pair","three")
    target.mkdir(parents=True)
    root=repo/"src/search"
    panel=(root/"panel_search.hpp").read_text(encoding="utf8")
    tree=(root/"bounded_search.hpp").read_text(encoding="utf8")
    body=(source/"build/search145.cpp").read_text(encoding="utf8")
    probe=(source/"build/probe145.cpp").read_text(encoding="utf8")
    shared='''#pragma once
#include <fstream>
#include <string>
namespace ledger171 {
inline std::string stamp;
inline std::ofstream out;
inline void emit(int d, int id, int cursor, int p, int p1, int p3) {
    out << stamp << '\\t' << d << '\\t' << id << '\\t' << cursor << '\\t'
        << p << '\\t' << p1 << '\\t' << p3 << '\\n';
    if (!out) throw std::runtime_error("frontier log");
}
}
'''
    head='#include "support171.hpp"\n'
    probe=head+edit(probe,"    if(!detail)return 3;",'''    if(!detail)return 3;
    ledger171::out.open(std::string(argv[4])+".parts");
    if(!ledger171::out)return 3;''')
    probe=edit(probe,"        audit145::sink.start(budget,variant);",
               "        ledger171::stamp=key;\n        audit145::sink.start(budget,variant);")
    body=head+edit(body,'#include "search/bounded_search.hpp"','#include "bounded_search.hpp"')
    at="        finalists.assign(s2_pool.begin(), s2_pool.begin() + k2);"
    panel=edit(panel,at,at+'''
        if (!audit145::sink.armed || k2!=2 || s2_pool.size()<3 ||
            s2_scores[s2_pool[1]]-s2_scores[s2_pool[2]]>20 ||
            distinct!=int(s2_pool.size()) || stage2_draws!=1)
            throw std::logic_error("wrong diagnostic family");
        '''+("finalists.push_back(s2_pool[2]);" if mode=="three" else "finalists[1]=s2_pool[2];"))
    at="                int val = ce.ply3_val;"
    panel=edit(panel,at,'''                ledger171::emit(draw_idx, i, cursor, ce.has_ply3 ? 3 : ce.has_ply1 ? 1 : 0,
                                ce.base, ce.ply3_val);
'''+at)
    if mode=="three":
        # Change work order only for the second column. Ties use the native key.
        at="                if (!run_ply4_draw_for_finalists(next_draw)) break;"
        panel=edit(panel,at,'''                if (next_draw==1) {
                    std::stable_sort(finalists.begin(),finalists.end(),[&](int a, int b) {
                        const int sa=model.score(candidates[a],track[a].s3_vals).total_score;
                        const int sb=model.score(candidates[b],track[b].s3_vals).total_score;
                        if(sa!=sb)return sa>sb;
                        return candidates[a].base_score > candidates[b].base_score;
                    });
                }
                const auto ok171=run_ply4_draw_for_finalists(next_draw);
                if (next_draw==1) {
                    std::sort(finalists.begin(),finalists.end(),[&](int a,int b) {
                        return canon_keys[a]<canon_keys[b];
                    });
                }
                if(!ok171)break;''')
    for name,code in [("support171.hpp",shared),("bounded_search.hpp",tree),("panel_search.hpp",panel),
                      ("study.cpp",body),("observer.cpp",probe)]:
        with (target/name).open("x",encoding="utf8",newline="\n") as f:
            f.write(code)


if __name__=="__main__":
    build(*map(Path,sys.argv[1:-1]),sys.argv[-1])
