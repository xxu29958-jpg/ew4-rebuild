"""Rescore already recorded complete genomes in two response models.
No new model or result is returned to a search. Requires observe228.py's
instrumented files and complete, identical action tables in both observations.
"""

from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
out.mkdir()
for f in ("sample.cpp", "observe227.inc", "clearance.cpp", "rollout.cpp"):
    (out / f).open("xb").write((src / f).read_bytes())
s = (src / "tactics.cpp").read_text("utf8")
target = '    trace("winner",best);'
assert s.count(target) == 1
s = s.replace(
    target,
    target
    + r"""
    // Additional input per row is the number of distinct ordered genomes
    // followed by the ordered actions. Restrict to direct, unedited menus.
    if(ctx.surge.entry_action>=0 || ctx.support.any) throw std::logic_error("other intervention");
    int count=0;
    if(!(std::cin>>count) || count<=0 || count>256) throw std::logic_error("missing list");
    for(int serial=0;serial<count;++serial) {
        OepGenome probe{};
        bool used[kMaxClusterFriendly]{};
        for (int i=0;i<n_units;++i) {
            int code;
            if(!(std::cin>>code)) throw std::logic_error("short query");
            const int u=(code>>8)-1,a=(code>>4)&15,f=code&15;
            if(u<0 || u>=n_units || used[u] || a>=ctx.action_counts[u] || f>=ctx.blitz_counts[u])
                throw std::logic_error("invalid genome");
            used[u]=true;
            probe.order[i]=static_cast<std::int8_t>(u);
            probe.action_idx[u]=static_cast<std::int8_t>(a);
            probe.blitz_idx[u]=static_cast<std::int8_t>(f);
        }
        for(int condition:{0,1}) {
            auto local=ctx;
            if(condition==0) {
                for(int e=0;e<local.initial_state.enemy_count;++e) {
                    auto& fo=local.initial_state.enemies[e];
                    fo.max_movement=fo.reference_movement;
                }
            }
            auto g=probe;
            LocalClusterState prior{};
            g.ply1_score=simulate_ply1_genome(local,g,prior).score;
            audit227::branch=3+serial*2+condition;
            audit227::row("scenario",audit227::branch,serial,condition);
            evaluate_flexible_horizon(local,g,prior,true,nullptr);
            audit227::branch=0;
            trace("valuation",g);
        }
    }
""",
)
(out / "tactics.cpp").open("x", encoding="utf8", newline="\n").write(s)
