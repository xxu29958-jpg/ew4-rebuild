from pathlib import Path
import sys
here,out=map(Path,sys.argv[1:3])
sys.path.insert(0,str(here))
from make145 import edit
s=(out/"detail183.cpp").read_text(encoding="utf8")
key="        const std::int8_t orig_idx = eu.tile_idx;"
s=edit(s,key,key+r'''
        // Keep the visible unit present and able to respond to later attacks.
        if(s2.tiles[orig_idx].world_tile==4860){
            std::cerr<<"pass\t"<<int(eslot)<<'\n';
            continue;
        }''')
with (out/"remain183.cpp").open("x",encoding="utf8",newline="\n")as f:f.write(s)
