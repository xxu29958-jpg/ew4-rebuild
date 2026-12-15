"""Fix breadth first. Stage two writes evidence, stage three also consumes it."""
from pathlib import Path
import sys
here,repo,prior,root=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit
out=root/"build"
out.mkdir(parents=True)
def save(f,s):
    with (out/f).open("x",encoding="utf8",newline="\n")as z:z.write(s)
panel=repo/"src/search"
prev=prior/"build"
query=(prev/"search145.cpp").read_text(encoding="utf8")
query=edit(query,'    ResponseFailures failures{routes, country};','''    ResponseFailures failures{routes, country};
    bool shared185 = true;''')
query=edit(query,'    using Key = theater_joint_detail::CommitmentKey;', '''    void reuse185(bool enabled) { shared185 = enabled; }
    using Key = theater_joint_detail::CommitmentKey;''')
query=edit(query,'            return enumerate_and_simulate_opponent_reactions(\n                m.board, m.defs, m.country, m.routes, s, base,',
                '''            ::permit185 = m.shared185;
            return enumerate_and_simulate_opponent_reactions(
                m.board, m.defs, m.country, m.routes, s, base,''')
model=(repo/"src/rules/theater_forward_model.cpp").read_text(encoding="utf8")
model=edit(model,'return failures->paid.excludes(group, describe);','return permit185 && failures->paid.excludes(group, describe);')
query=edit(query,'            const bool reuse = !misses.empty()', '            ::permit185 = m.shared185;\n            const bool reuse = !misses.empty()')
path=(panel/"panel_search.hpp").read_text(encoding="utf8")
path=edit(path,'    const int s2_before =', '    if constexpr(requires{model.reuse185(false);})model.reuse185(false);\n    const int s2_before =')
path=edit(path,'    const int s3_before =', '    if constexpr(requires{model.reuse185(true);})model.reuse185(true);\n    const int s3_before =')
save("stage.cpp",'extern bool permit185;\n'+query.replace('"search/bounded_search.hpp"','"bounded_search.hpp"'))
save("model.cpp","bool permit185 = true;\n"+model)
save("panel_search.hpp",path)
save("bounded_search.hpp",(panel/"bounded_search.hpp").read_text(encoding="utf8"))
