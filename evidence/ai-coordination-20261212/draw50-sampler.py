from pathlib import Path
import sys, subprocess
revision = 'c8312c2e01f2aea15dad55f9d373179ccedc6740'
f = subprocess.check_output(['git','show',revision+':src/rules/theater_ismcts.cpp']).decode('utf8')
key = 'std::uint64_t rng = belief.info_set_hash +'
assert f.count(key)==1
f='#include <cstdint>\nextern std::uint64_t study_sample_seed;\n'+f.replace(key,'std::uint64_t rng = (study_sample_seed ? study_sample_seed : belief.info_set_hash) +')
with Path(sys.argv[1]).open('x',encoding='utf8',newline='\n')as out:out.write(f)
