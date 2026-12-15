"""Probe the local supply predicate without altering the rollout, the trial or the command."""
import sys
from pathlib import Path
sys.path.insert(0,sys.argv[1])
from make145 import edit
repo,src,out=map(Path,sys.argv[2:5])
out.mkdir()
shared='''#pragma once
#include <fstream>
#include <string>
#include <stdexcept>
namespace link173 {
inline std::string stamp;
inline std::ofstream out;
inline int sequence=0;
}
'''
head='#include "log173.hpp"\n'
probe=(src/"build/probe145.cpp").read_text(encoding="utf-8")
probe=head+edit(probe,"    if(!detail)return 3;",'''    if(!detail)return 3;
    link173::out.open(std::string(argv[4])+".cuts");
    if(!link173::out)return 3;''')
probe=edit(probe,"        audit145::sink.start(budget,variant);",'''        link173::stamp=key;
        link173::sequence=0;
        audit145::sink.start(budget,variant);''')
import subprocess
body=head+subprocess.check_output(["git","-C",repo,"show",
    "a74ebb711de3464749559decad75c3893e7ebae2:src/rules/theater_forward_model.cpp"]).decode("utf8").replace("\r\n","\n")
at='    auto eval_restore_link = [&]() {'
body=edit(body,at,'''    bool attempted173=false, valid173=false, bound173=false;
    int value173=0, before173=0;
    const int seq173=++link173::sequence;
'''+at)
at='''            AbstractTheaterWorld w = reaction.world;
            if (auto* tgt = w.find(sec_id)) {
                if (static_cast<std::int64_t>(tgt->own_strength) + tgt->uncommitted_reserve_strength >='''
body=edit(body,at,'''            attempted173=true;
            before173=best.post_counter_eval;
'''+at)
at='''                    tgt->supply_health = std::min(100, tgt->supply_health + 22);
                    }'''
body=edit(body,at,at+'''
                    valid173=true;''')
at='''            if (alternatives || eval > best.post_counter_eval) {
                const int link_to'''
body=edit(body,at,'''            value173=eval;
'''+at)
at='''                if (actor.eta < 99) consider(CounteractionOutcome{"restore_link"'''
body=edit(body,at,'''                bound173=actor.eta<99;
'''+at)
at="    // Counter 4: Exploit enemy thinning in secondary theater if opponent committed reserves away."
body=edit(body,at,'''    if (attempted173) {
        std::int64_t pool=0, identified=0;
        for (const auto& res:sec->uncommitted_reserves) {
            pool+=res.strength;
            if(sec->own_fronts && reserve_source_front(board,reaction.world,*sec,res.id,res.tile)>=0)
                identified+=res.strength;
        }
        auto& log=link173::out;
        log<<link173::stamp<<' '<<seq173<<' '<<sec_id<<' '<<bayes<<' '<<reaction.response.kind
            <<' '<<sec->subfront_count<<' '<<sec->own_strength<<' '<<sec->enemy_strength
            <<' '<<sec->uncommitted_reserve_strength<<' '<<pool<<' '<<identified
            <<' '<<sec->pre_reaction_own_strength<<' '<<valid173<<' '<<bound173
            <<' '<<(alternatives!=nullptr)<<' '<<reaction.post_reaction_eval<<' '<<before173
            <<' '<<value173<<' '<<(best.kind=="restore_link")<<' '<<nodes_evaluated<<'\\n';
        if (!log) throw std::runtime_error("link log");
    }
'''+at)
for f,s in [("observer.cpp",probe),("model.cpp",body),("log173.hpp",shared)]:
    with (out/f).open("x",encoding="utf8",newline="\n") as h:
        h.write(s)
