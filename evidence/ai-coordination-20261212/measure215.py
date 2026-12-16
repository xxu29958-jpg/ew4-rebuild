"""Generate a separate full-step verification target from this checkout.
Usage: python measure215.py ROOT NEW_OUTDIR COMMIT_SHA
"""
from pathlib import Path
import sys,subprocess
repo,out=map(Path,sys.argv[1:3])
if __name__!="__main__":raise ImportError("run as standalone script")
rev=sys.argv[3]
if len(rev)!=40 or any(x not in '0123456789abcdef' for x in rev):raise ValueError("full source commit required")
if not out.exists():
    out.mkdir(parents=True)
    names=subprocess.check_output(["git","-C",str(repo),"ls-tree","-r","--name-only","-z",rev,"--","src","CMakeLists.txt","cmake","tools"]).decode().split("\0")
    if subprocess.check_output(["git","-C",str(repo),"rev-parse","--verify",rev+"^{commit}"]).decode().strip()!=rev:raise RuntimeError()
    for file in names:
        if not file:continue
        p=repo/file
        t=out/file
        t.parent.mkdir(exist_ok=True,parents=True)
        if t.exists() or p.is_symlink():raise RuntimeError(file)
        t.write_bytes(subprocess.check_output(["git","-C",str(repo),"show",rev+":"+file]))
else:raise FileExistsError(out)
sys.path.insert(0,str(Path(__file__).resolve().parent))
from witness215 import instrument
instrument(out)
obs=subprocess.check_output(["git","-C",str(repo),"show",rev+":evidence/ai-coordination-20261212/capture200.cpp"]).decode("utf8")
start=obs.index("        if (natural) {")
body=r'''        stats214::side=0;
        std::cout << "BEG\t" << j << '\n';
        if (std::stoi(argv[2]) == 2) {
            const auto t=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);
            for (const auto& c : t.candidates) {
                std::cout << "R\t" << c.id << '\t' << c.label << '\t' << c.feasible << '\t' << bool(c.surge) << '\t'
                      << c.nodes_evaluated << '\t' << c.root_visits << '\t' << c.search_horizon << '\t'
                      << c.allocator_stage_reached << '\t' << c.opponent_reply_coverage << '\t'
                      << c.base_score << '\t' << c.expected_belief_score << '\t' << c.worst_belief_score << '\t'
                      << c.switch_penalty << '\t' << c.total_score << '\t' << (t.chosen_candidate_id == c.id)
                      << '\t' << audit145::commitment(c) << '\n';
            }
            emit(t,t,std::to_string(j),0,0);
            check(observation::pending.empty());
            continue;
        }
'''
add='namespace stats214 { int side=0, epoch=0, ticket=-1, draw=0; }\n'
(out/'observe.cpp').write_text("#define EW4_EXTENSION_TRACE 1\n"+add+obs[:start]+body+obs[start:],encoding="utf8",newline="\n")
p=out/'observe.cpp'
s=p.read_text("utf8")
old='    observation::pending.back().events.push_back(t);'
assert s.count(old)==1
s=s.replace(old,old+r'''
    std::cout<<"USED\t"<<int(t.phase)<<'\t'<<t.candidate<<'\t'<<t.draw<<'\t'<<t.before<<'\t'<<t.after<<'\n';''')
p.write_text(s,encoding='utf8',newline='\n')
