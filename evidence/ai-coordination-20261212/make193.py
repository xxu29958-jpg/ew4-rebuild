"""Attach an isolated projection observer to the first national decision."""
import sys
from pathlib import Path
here,repo,out=map(Path,sys.argv[1:4])
sys.path.insert(0,str(here))
from make145 import edit,install
folder=out/"build"
install(repo,here,folder)
p=(folder/"probe145.cpp").read_text(encoding="utf-8")
s=(folder/"search145.cpp").read_text(encoding="utf-8")
header='''#include <fstream>
#include <string>
namespace orders193 { inline std::ofstream log;inline std::string current; }
'''
p=edit(p,"    if(!detail)return 3;",'''    orders193::log.open(std::string(argv[4])+".orders");
    if(!detail||!orders193::log)return 3;''')
p=edit(p,"        audit145::sink.start(budget,variant);",'''        orders193::current=key;
        audit145::sink.start(budget,variant);''')
s=edit(s,"        audit145::Observed observed;",r'''        auto& ledger=orders193::log;
        const auto& key193=orders193::current;
        for(const auto& st:initial.sectors){
            if(!st.commander)throw std::logic_error("missing officer view");
            ledger<<key193<<" S "<<st.sector<<' '<<st.local_funds[0]<<' '<<st.local_funds[1]<<' '
                  <<st.commander->lead_commander_id<<' '<<st.commander->merit_recognition<<' '
                  <<st.player_owned<<'\n';
        }
        for(const auto& x:trace.candidates)for(const auto& y:trace.candidates){
            if(x.id>=y.id||!x.feasible||!y.feasible)continue;
            ledger<<key193<<" E "<<x.id<<' '<<y.id<<' '<<model.same_projection(x,y)<<'\n';
        }
        if(!ledger)throw std::logic_error("trace");
        audit145::Observed observed;''')
for n,c in [("probe193.cpp",p),("search193.cpp",s)]:
    with (folder/n).open('x',encoding="utf8",newline="\n")as f:f.write(header+c)
