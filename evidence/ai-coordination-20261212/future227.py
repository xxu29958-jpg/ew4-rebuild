"""Emit two conditional continuations at a changed review on an observation build.
The real action is chosen first. Never link the resulting sources into a client.
"""

import sys
from pathlib import Path

source, observation, out = map(Path, sys.argv[1:])
out.mkdir(parents=True)


def splice(s, at, t):
    if s.count(at) != 1:
        raise ValueError(at)
    return s.replace(at, t + at)


def emit(name, s):
    with (out / name).open("x", encoding="utf8", newline="\n") as f:
        f.write(s)


for name in ["sample.cpp", "observe227.inc", "clearance.cpp"]:
    emit(name, (observation / name).read_text("utf8"))
s = (observation / "tactics.cpp").read_text("utf8")
s = splice(s, "namespace ew4::rules {", "namespace audit227 {inline int branch=0;}\n")
s = splice(
    s,
    "                pop[0] = *extra;",
    r"""                // These are separate offline checks. They cannot contribute
                // to rank, reuse or scheduling. The winner is already known.
                for (int branch : {1,2}) {
                    auto z=branch==1?pop[0]:*extra;
                    const auto expected=z;
                    LocalClusterState offline{};
                    z.ply1_score=simulate_ply1_genome(ctx,z,offline).score;
                    audit227::branch=branch;
                    evaluate_flexible_horizon(ctx,z,offline,true,nullptr);
                    audit227::branch=0;
                    if (z.rank_key!=expected.rank_key || z.total_score!=expected.total_score ||
                        z.ply3_gain!=expected.ply3_gain || z.ply2_delta!=expected.ply2_delta)
                        throw std::logic_error("forecast mismatch");
                    trace(branch==1?"refcheck":"newcheck",z);
                }
""",
)
emit("tactics.cpp", s)
s = (source / "src/rules/ai_oep_rollout.cpp").read_text("utf8")
s = '#include "observe227.inc"\nnamespace audit227 {inline int branch=0;}\n' + s
head, tail = s.split("    int ply3_breaches = 0;")
tail = splice(
    tail,
    "        if (best_kind == OepActionKind::move_only) {",
    r"""        if (audit227::branch) {
            const auto world=[&](int t){return t<0?-1:s3.tiles.at(t).world_tile;};
            const auto& dest=s3.tiles.at(best_land);
            audit227::row("third",audit227::branch,oi,int(fslot),world(orig_idx),
                          int(best_kind),world(best_land),world(best_tgt),int(fu.strength),
                          int(dest.owner_side),int(dest.occupant_side),int(dest.city_value),
                          int(ctx.objective_idx<0?-1:world(ctx.objective_idx)),best_sc);
        }

""",
)
tail = splice(
    tail,
    "    // Compute S_2 -> S_3 continuation gain.",
    r"""    if (audit227::branch) {
        audit227::row("payoff",audit227::branch,objective_value(ctx,s2),objective_value(ctx,s3),ply3_breaches);
        for (int i=0;i<s3.tile_count;++i) {
            const auto& t2=s2.tiles.at(i); const auto& t3=s3.tiles.at(i);
            if(t2.city_value>0 || i==ctx.objective_idx) {
                audit227::row("location",audit227::branch,t3.world_tile,int(t2.city_value),int(t2.owner_side),
                    int(t2.occupant_side),int(t3.owner_side),int(t3.occupant_side));
            }
        }
    }
""",
)
emit("rollout.cpp", head + "    int ply3_breaches = 0;" + tail)
