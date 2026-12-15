from pathlib import Path
import sys
p,q=map(Path,sys.argv[1:])
s=(p/'src/rules/theater_ismcts.cpp').read_text(encoding='utf8')
x="    ew4::search::run(model, limits, canonical_count, trace);"
assert s.count(x)==1
s=s.replace(x,x+"""
    extern void observe_context147(const std::vector<SectorData>&,const CombatSnapshot&,int);
    observe_context147(sectors,board,country);""")
(q/'observe.cpp').open('x',encoding='utf8',newline='\n').write(s)
