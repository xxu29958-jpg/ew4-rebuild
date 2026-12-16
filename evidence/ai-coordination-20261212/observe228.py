"""More detail on the simulated response. Generated files stay in the observation tree."""

from pathlib import Path
import sys

old, out = map(Path, sys.argv[1:])


def before(s, at, extra):
    if s.count(at) != 1:
        raise ValueError(at)
    return s.replace(at, extra + at)


def put(name, text):
    with (out / name).open("x", encoding="utf8", newline="\n") as f:
        f.write(text)


for a in ["sample.cpp", "clearance.cpp", "observe227.inc"]:
    put(a, (old / a).read_text("utf8"))
t = (old / "tactics.cpp").read_text("utf8")
t = before(
    t,
    "    audit227::Witness reference;",
    r"""    auto report_actor = [&](int role, int slot, const SimUnit& u) {
        const int tile=ctx.initial_state.tiles.at(u.tile_idx).world_tile;
        if(!is_tile_directly_visible(position,vis,tile)) throw std::logic_error("unobserved actor");
        const auto& cell=position.tiles.at(tile);
        auto unit=cell.unit.value();
        const int side=cell.force_country().value();
        const int reset=refreshed_movement(unit,definitions);
        audit227::row("projection",role,slot,side,tile,unit.identity,int(unit.equipment),unit.turns_isolated,
            int(u.movement),int(u.max_movement),reset,int(u.morale),int(u.behavior),int(u.category),
            int(u.transported),int(u.is_garrison_reserved));
    };
    for(int i=0;i<n_units;++i) report_actor(1,i,ctx.initial_state.friendlies[i]);
    for(int i=0;i<ctx.initial_state.enemy_count;++i) report_actor(2,i,ctx.initial_state.enemies[i]);
    for(int i=0;i<ctx.initial_state.spent_friendly_count;++i) report_actor(3,i,ctx.initial_state.spent_friendlies[i]);
""",
)
put("tactics.cpp", t)
t = (old / "rollout.cpp").read_text("utf8")
t = before(
    t,
    "        if (best_kind == OepActionKind::move_only) {\n            (void)sim_execute_move(ctx, s2, 2, eslot, best_land);",
    r"""        if(audit227::branch) {
            const auto world=[&](int x){return x<0?-1:s2.tiles.at(x).world_tile;};
            audit227::row("second",audit227::branch,oi,int(eslot),world(orig_idx),int(best_kind),
                          world(best_land),world(best_tgt),best_score,int(eu.movement),int(eu.strength));
        }
""",
)
t = before(
    t,
    "        // 2a. Stationary attacks",
    r"""        const auto stationary = [&] {
            if (audit227::branch) audit227::row("stationary",audit227::branch,oi,int(eslot),
                best_tgt<0?-1:s2.tiles.at(best_tgt).world_tile,best_score);
        };
""",
)
t = before(t, "        // 2b. Moves & move-attacks", "        stationary();\n")
t = before(
    t,
    "    // The historical path first models spent units",
    r"""    if(audit227::branch) {
        for(int e=0;e<s2.enemy_count;++e) {
            const auto& foe=s2.enemies[e];
            audit227::row("after",audit227::branch,e,int(foe.alive),int(foe.strength),
                         foe.tile_idx<0?-1:s2.tiles.at(foe.tile_idx).world_tile);
        }
    }

""",
)
put("rollout.cpp", t)
