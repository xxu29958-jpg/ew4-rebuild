"""Offline observation on the generated copy from counter226.py only."""

from pathlib import Path
import sys

source, prepared, dest = map(Path, sys.argv[1:])
dest.mkdir()
roll = (source / "src/rules/ai_oep_rollout.cpp").read_text("utf8")
driver = (prepared / "counter.cpp").read_text("utf8")
header = "#include <iostream>\nnamespace shadow230 { inline int slot=-2; }\n"
old = "    evaluate_flexible_horizon(c,proposal,state,true,nullptr);"
assert driver.count(old) == 1
driver = driver.replace(old, "    shadow230::slot=slot;\n" + old + "\n    shadow230::slot=-2;")
old = "        if (best_kind == OepActionKind::move_only) {"
assert roll.count(old) >= 1
i = roll.index(old, roll.index("int simulate_ply2_opponent_turn("))
j = roll.index("\n    }", i)
roll = (
    roll[:i]
    + r"""        if (shadow230::slot>=-1) {
            auto tile=[&](int i){return i>=0?s2.tiles[i].world_tile:-1;};
            const int src=tile(orig_idx);
            const auto& actor=ctx.board->tiles.at(src);
            std::cerr<<"TRY\t"<<shadow230::slot<<'\t'<<oi<<'\t'<<int(eslot)<<'\t'
                     <<actor.force_country().value_or(-1)<<'\t'<<(actor.unit?actor.unit->identity:0)<<'\t'
                     <<ctx.enemy_turn[eslot]<<'\t'<<int(eu.movement)<<'\t'<<src<<'\t'<<tile(best_land)
                     <<'\t'<<tile(best_tgt)<<'\t'<<int(best_kind)<<'\t'<<best_score<<'\t'<<int(eu.strength)
                     <<'\t'<<int(s2.friendlies[0].strength)<<'\n';
        }
"""
    + roll[i:j]
    + r"""
        if (shadow230::slot>=-1) {
            const auto& f=s2.friendlies[0];
            std::cerr<<"END\t"<<shadow230::slot<<'\t'<<oi<<'\t'<<int(eu.strength)<<'\t'
                     <<(eu.tile_idx>=0?s2.tiles[eu.tile_idx].world_tile:-1)<<'\t'<<int(f.strength)
                     <<'\t'<<f.alive<<'\n';
        }"""
    + roll[j:]
)
for f, s in [("inspect.cpp", driver), ("reply.cpp", roll)]:
    (dest / f).open("x", encoding="utf8", newline="\n").write(header + s)
