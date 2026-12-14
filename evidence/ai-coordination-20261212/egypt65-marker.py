"""Expose the current projection through a temporary copy of the normal entry."""
from pathlib import Path
import sys

repo, out = map(Path, sys.argv[1:])
src = (repo / "src/rules/ai_oep_tactics.cpp").read_text(encoding="utf8")
needle = "    const auto& surge = ctx.surge;"
if src.count(needle) != 1:
    raise RuntimeError("Unrecognized selection boundary")
add = r"""
    const int origin = lead_request.source;
    const auto& start = ctx.initial_state.tiles[ctx.initial_state.friendlies[0].start_tile_idx];
    std::cout << "SITE\t" << probe_step << '\t' << origin << '\t' << start.world_tile << '\t'
              << seed << '\t' << start.city_value << '\t' << start.initially_threatened_own_site << '\t'
              << ctx.w_def << '\t' << best.total_score << '\t' << best.rank_key << '\n';
    for (const auto& foe : scan.visible_enemies) {
        const int d = position.grid.distance(origin,foe.tile);
        if (d > 12) continue;
        std::cout << "FOE\t" << probe_step << '\t' << foe.tile << '\t'
                  << position.tiles.at(foe.tile).unit->identity << '\t' << d << '\t'
                  << foe.move_radius << '\t' << foe.max_range << '\t' << int(foe.category) << '\n';
    }
    for (const auto& ep : scan.epistemic_threats)
        if (position.grid.distance(origin,ep.tile) <= 2)
            std::cout << "BELIEF\t" << probe_step << '\t' << ep.tile << '\t' << ep.prob_permille << '\n';
"""
src = "#include <iostream>\nextern int probe_step;\n" + src.replace(needle, add + needle)
with (out / "marker65.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(src)
