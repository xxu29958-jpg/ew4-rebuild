"""Generate the three mechanism controls on scratch files."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from focus255 import create, change

def write(root,dir):
    dir.mkdir()
    file=dir/"counter.cpp"
    create(root,file)
    t=file.read_text("utf8")
    marker="                        if (active && effect != algorithms::Revision::changed) {"
    t=change(t,marker,r"""                        const int bit = effect==algorithms::Revision::unbound?1:
                                        effect==algorithms::Revision::unchanged?2:3;
                        ++audit253::counts[bit];
                        if (active && (audit253::mask & bit) && effect != algorithms::Revision::changed) {""")
    t=change(t,"                            ossf.mission = FrontMission::advance;\n                            if (active) {",
             """                            ossf.mission = FrontMission::advance;
                            if (active && audit253::mask==3) {""")
    file.write_text(t,"utf8",newline="\n")


if __name__=="__main__":
    write(*map(Path,sys.argv[1:]))
