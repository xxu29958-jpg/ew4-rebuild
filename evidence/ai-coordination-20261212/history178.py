"""Instrument only the first country decision. Re-check inherited negative evidence outside billing."""
from pathlib import Path
import sys
here,repo,root=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit
prefix='''#pragma once
#include <fstream>
#include <string>
#include <stdexcept>
namespace continuation178 {
inline std::string stamp;
inline std::ofstream out;
inline int pass=0;
}
'''
h='#include "history178.hpp"\n'
probe=h+(root/"probe145.cpp").read_text(encoding="utf-8")
probe=edit(probe,"    if(!detail)return 3;",'''    if(!detail)return 3;
    continuation178::out.open(std::string(argv[4])+".cuts");
    if(!continuation178::out)return 3;''')
probe=edit(probe,"        audit145::sink.start(budget,variant);",'''        continuation178::stamp=key;
        continuation178::pass=0;
        audit145::sink.start(budget,variant);''')
model=h+(repo/"src/rules/theater_forward_model.cpp").read_text(encoding="utf8")
at='    auto excludes = [&](std::size_t source, int target, unsigned need = 0u) {'
model=edit(model,at,'''    const int visit178=++continuation178::pass;
'''+at)
at='        return absent.excludes(source, target, need) || (active && inherited && inherited->excludes(source, target, need));'
model=edit(model,at,'''        if (!absent.excludes(source, target, need) && active && inherited && inherited->excludes(source, target, need)) {
            EnemySelections::Scan scan(need);
            auto check=pick_reachable_enemy(board, reach_cache, post_action.sectors.at(source),target,
                                           calibrated,config.reserve_reach_turns,nullptr,&scan);
            if (check.id) throw std::logic_error("selection evidence invalid");
            auto& out=continuation178::out;
            out<<continuation178::stamp<<' '<<visit178<<' '<<source<<' '<<target<<' '<<need
               <<' '<<nodes_evaluated<<' '<<config.max_node_budget<<'\\n';
            if(!out)throw std::logic_error("history write");
        }
'''+at)
for f,s in [("observer178.cpp",probe),("model178.cpp",model),("history178.hpp",prefix)]:
    with (root/f).open("x",encoding="utf8",newline="\n") as target:
        target.write(s)
