"""Counterfactual on the older, pre-cap observer. No extra route in search."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from focus255 import create, change


def make(parent, out):
    create(parent,out)
    t=out.read_text("utf8")
    t=change(t,"        bool exploited = false;","        bool exploited = false;\n        bool retained = false;")
    t=change(t,"""                        ossf.mission = FrontMission::advance;
                        refresh_sector_bayes(other, opri);""","""                        retained = active && ossf.state.target_tile!=push_to;
                        if(!retained) {
                            ossf.mission = FrontMission::advance;
                            refresh_sector_bayes(other, opri);
                        }""")
    t=change(t,"""        if (exploited) {
            const int eval = evaluate_abstract_world(w, defs, country, nation);""","""        if (exploited) {
            const int eval = retained ? reaction.post_reaction_eval : evaluate_abstract_world(w, defs, country, nation);""")
    t=change(t,"push_to, push_eta});","push_to, push_eta, retained});")
    out.write_text(t,"utf8",newline="\n")


if __name__=="__main__":
    make(*map(Path,sys.argv[1:]))
