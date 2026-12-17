"""Generate a save replayer without any observer or strategy-side edits."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent


def driver():
    common=(here/'parents52-capture.cpp').read_text('utf8').split('struct Actor {')[0]
    common='\n'.join(line for line in common.splitlines() if not line.startswith('#pragma'))+'\n'
    identity=(here/'readback254.hpp').read_text('utf8').split('inline auto id(')[1].split('\n}')[0]
    replay=(here/'drive264.cpp').read_text('utf8')
    replay='int main('+replay.split('int main(')[1]
    replay=replay[:replay.index('    std::ofstream audit')]+'    int tick=0;\n'+replay[replay.index('    std::istringstream file'):]
    replay=replay[:replay.index('        observe262::proposed.clear')] + replay[replay.index('        while(eligible())'):]
    replay=replay.replace('readback254::id','identifier').replace('argc!=3','argc!=2')
    replay='\n'.join(line for line in replay.splitlines() if not line.lstrip().startswith(('audit<<','audit.flush()')))
    return common+'inline auto identifier('+identity+'\n}\n'+replay+'\n'


if __name__=='__main__':
    with Path(sys.argv[1]).open('x',encoding='utf8',newline='\n') as out:out.write(driver())
