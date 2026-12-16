"""Replay two different coverage contracts for already traced sites only.
All route answers are local offline observations made outside the search.
Neither counterfactual is a policy option.
"""
from pathlib import Path
import sys
import subprocess

root,d=map(Path,sys.argv[1:3])
here=Path(sys.argv[3])if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit
d.mkdir()
subprocess.run([sys.executable,'-B','-I','-S','-X','utf8',here/'record259.py',root,d/'old',here],check=True)


def emit(name,content):
    with (d/name).open('x',encoding='utf8',newline='\n')as f:f.write(content)


def old(f):return (d/'old'/f).read_text('utf8')


emit("seen259.hpp",old("seen259.hpp")+r'''
#include <map>
#include <tuple>
namespace observation259 {
inline int type=0;
inline std::map<std::tuple<std::string,std::uint64_t,int,int>,int> alternatives;
}
''')
t=edit(old("run.cpp"),"if(argc!=3","if(argc!=5")
t=edit(t,'    observation259::rows.open(argv[2]);',r'''    observation259::rows.open(argv[2]);
    observation259::type=std::stoi(argv[3]);
    if(observation259::type<1 || observation259::type>2) throw std::logic_error("contract");
    std::ifstream routes(argv[4]);
    std::string from;
    std::uint64_t actor261;
    int origin,focus,eta;
    while(routes>>from>>actor261>>origin>>focus>>eta)
        if(!observation259::alternatives.emplace(std::tuple{from,actor261,origin,focus},eta).second)
            throw std::logic_error("duplicate measurement");
    if(!routes.eof())throw std::logic_error("bad table");''')
emit('run.cpp',t)
t=edit(old("forward.cpp"),"                dst->relief_strength = sat_add_int(dst->relief_strength, credit);",r'''                if(observation259::open && active && site>=0 && site!=dir.target) {
                    const auto row=observation259::alternatives.find({observation259::key,rid,res.tile,site});
                    if(observation259::type==1) credit=0;
                    else if(row==observation259::alternatives.end())
                        observation259::note("unknown",rid,res.tile,site);
                    else credit=row->second>2?0:arrival(res.strength,std::max(eta,row->second));
                    observation259::note("alt",rid,res.tile,site,dir.target,eta,effective_add,credit);
                }
                dst->relief_strength = sat_add_int(dst->relief_strength, credit);''')
emit('forward.cpp',t)
