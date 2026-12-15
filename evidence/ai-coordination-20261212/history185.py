"""Instrument only the first country decision. Re-check each new exclusion with fresh routes outside billing."""
from pathlib import Path
import sys
here,repo,root=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit
prefix='''#pragma once
#include <fstream>
#include <string>
#include <stdexcept>
#include <cstdint>
#include <vector>
namespace continuation185 {
inline std::string stamp;
inline std::ofstream out,work;
inline unsigned need=0;
inline int pass=0;
inline const std::vector<std::uint8_t>* sight=nullptr;
}
'''
h='#include "history185.hpp"\n'
probe=h+(root/"probe145.cpp").read_text(encoding="utf-8")
probe=edit(probe,"    if(!detail)return 3;",'''    if(!detail)return 3;
    continuation185::out.open(std::string(argv[4])+".cuts");
    continuation185::work.open(std::string(argv[4])+".work");
    if(!continuation185::out||!continuation185::work)return 3;''')
probe=edit(probe,"        audit145::sink.start(budget,variant);",'''        continuation185::stamp=key;
        continuation185::pass=0;
        audit145::sink.start(budget,variant);''')
model=h+(repo/"src/rules/theater_forward_model.cpp").read_text(encoding="utf8")
search=h+(root/"search145.cpp").read_text(encoding="utf8")
at="          sectors(summaries), reserves(pool), by_id(roster), routes(paths), config(options), initial(root) {}"
search=edit(search,at,at[:-1]+" continuation185::sight = &sight; }")
at='    const auto failed_routes ='
model=edit(model,at,'''    const int visit185=++continuation185::pass;
'''+at)
at='        if (!record_miss) return failures->paid.excludes(group, describe);'
model=edit(model,at,r'''        if (!record_miss) {
            if (!failures->paid.excludes(group, describe)) return false;
            const unsigned need=continuation185::need;
            EnemySelections::Scan exact(need);
            if(!continuation185::sight)throw std::logic_error("missing observer");
            ReachabilityCache fresh(board, defs, *continuation185::sight, config.reserve_reach_turns);
            auto check=pick_reachable_enemy(board, fresh, sector,target,calibrated,
                                           config.reserve_reach_turns,nullptr,&exact);
            if (check.id) throw std::logic_error("false exclusion");
            std::vector<ResponseFailures::Request> requests;
            describe(requests);
            auto& out=continuation185::out;
            out<<continuation185::stamp<<' '<<visit185<<' '<<source<<' '<<target<<' '<<need
               <<' '<<nodes_evaluated<<' '<<config.max_node_budget<<' '<<(record!=nullptr)
               <<' '<<requests.size()<<'\n';
            if(!out)throw std::logic_error("history write");
            return true;
        }''')
at='        if (!failed_routes(source, target, scan, false)) return false;'
model=edit(model,at,'        continuation185::need=need;\n'+at)
panel=repo/"src/search"
body=(panel/"panel_search.hpp").read_text(encoding='utf8')
at='                rep_cnt = static_cast<int>(rxs.size());'
body=edit(body,at,r'''                continuation185::work << continuation185::stamp << ' ' << i << ' ' << draw_idx
                    << ' ' << cursor - trace.nodes_evaluated << ' ' << ce.path.avoided_probes()
                    << ' ' << ordinary_avoided << ' ' << probe_avoided << '\n';
'''+at)
search=edit(search,'#include "search/bounded_search.hpp"','#include "bounded_search.hpp"')
for f,s in [("observer185.cpp",probe),("model185.cpp",model),("search185.cpp",search),("history185.hpp",prefix),
            ("bounded_search.hpp",(panel/"bounded_search.hpp").read_text(encoding="utf8")),("panel_search.hpp",body)]:
    with (root/f).open("x",encoding="utf8",newline="\n") as target:
        target.write(s)
