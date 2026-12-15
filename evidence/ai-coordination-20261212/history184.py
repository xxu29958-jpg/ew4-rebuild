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
namespace continuation184 {
inline std::string stamp;
inline std::ofstream out;
inline int pass=0;
inline const std::vector<std::uint8_t>* sight=nullptr;
}
'''
h='#include "history184.hpp"\n'
probe=h+(root/"probe145.cpp").read_text(encoding="utf-8")
probe=edit(probe,"    if(!detail)return 3;",'''    if(!detail)return 3;
    continuation184::out.open(std::string(argv[4])+".cuts");
    if(!continuation184::out)return 3;''')
probe=edit(probe,"        audit145::sink.start(budget,variant);",'''        continuation184::stamp=key;
        continuation184::pass=0;
        audit145::sink.start(budget,variant);''')
model=h+(repo/"src/rules/theater_forward_model.cpp").read_text(encoding="utf8")
search=h+(root/"search145.cpp").read_text(encoding="utf8")
at="          sectors(summaries), reserves(pool), by_id(roster), routes(paths), config(options), initial(root) {}"
search=edit(search,at,at[:-1]+" continuation184::sight = &sight; }")
at='    const auto failed_routes ='
model=edit(model,at,'''    const int visit184=++continuation184::pass;
'''+at)
at='        if (!record_miss) return failures->paid.excludes(group, describe);'
model=edit(model,at,r'''        if (!record_miss) {
            if (!failures->paid.excludes(group, describe)) return false;
            EnemySelections::Scan scan(need);
            if(!continuation184::sight)throw std::logic_error("missing observer");
            ReachabilityCache fresh(board, defs, *continuation184::sight, config.reserve_reach_turns);
            auto check=pick_reachable_enemy(board, fresh, sector,target,calibrated,
                                           config.reserve_reach_turns,nullptr,&scan);
            if (check.id) throw std::logic_error("false exclusion");
            std::vector<ResponseFailures::Request> requests;
            describe(requests);
            auto& out=continuation184::out;
            out<<continuation184::stamp<<' '<<visit184<<' '<<source<<' '<<target<<' '<<need
               <<' '<<nodes_evaluated<<' '<<config.max_node_budget<<' '<<(record!=nullptr)
               <<' '<<requests.size()<<'\n';
            if(!out)throw std::logic_error("history write");
            return true;
        }''')
for f,s in [("observer184.cpp",probe),("model184.cpp",model),("search184.cpp",search),("history184.hpp",prefix)]:
    with (root/f).open("x",encoding="utf8",newline="\n") as target:
        target.write(s)
