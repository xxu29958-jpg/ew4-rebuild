"""Isolate each transferred field on preselected cuts with the full decision cap unchanged."""
from pathlib import Path
import sys
here=Path(sys.argv[3]) if len(sys.argv)>3 else Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit
root,d=map(Path,sys.argv[1:3])
d.mkdir()
code=(root/"src/rules/theater_joint_candidates.cpp").read_text("utf8")
code=edit(code,"                sec.select_attack({pri.target_tile, pri.attack_target_value, 0,\n"
               "                                   sec.subfront_target_unobserved_prior[axis], pri.best_target_distance});",
               """                sec.select_attack({pri.target_tile, (take259 & 2) ? pri.attack_target_value : sec.attack_value, 0,
                                   (take259 & 4) ? sec.subfront_target_unobserved_prior[axis] : sec.target_unobserved_prior,
                                   (take259 & 1) ? pri.best_target_distance : sec.best_target_distance});""")
with (d/"portion.cpp").open("x",encoding="utf8",newline="\n")as f:f.write("extern const int take259;\n"+code)
for bit in (1,2,4):
    with (d/("read"+str(bit)+".cpp")).open("x",encoding="utf8",newline="\n")as f:
        f.write("extern const int take259="+str(bit)+";\n")
