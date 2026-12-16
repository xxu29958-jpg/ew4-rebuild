"""Build two translation units for observation ONLY from the revised tree."""
from pathlib import Path
import sys


def replace(src, anchor, with_text):
    if src.count(anchor) != 1:
        raise RuntimeError(anchor)
    return src.replace(anchor, with_text)


def emit(source, folder):
    code = source / "src/rules"
    folder.mkdir(exist_ok=False)
    filename = "theater_forward_state.cpp"
    state = (code / filename).read_text("utf8")
    start = state.index("            if (active) {\n                st->order_march_turns")
    end = state.index("                if (k == pri_idx) {", start)
    middle = state[start:end]
    middle = replace(middle, "if (active) {", "if (active && audit253::preserve()) {")
    middle = replace(middle, "for (int k = 0; k < n_sf; ++k) {", """for (int pass = 0; pass < n_sf; ++pass) {
                const int k = audit253::reverse() ? n_sf - 1 - pass : pass;
                ++audit253::counts[0];
                if (n_sf == 2) {
                    ++audit253::counts[1];
                    const auto& partner = st->sim_subfronts[static_cast<std::size_t>(1 - k)];
                    const auto split = [](int v) {return std::clamp(v,62,250);};
                    if (partner.initial_enemy_strength != partner.state.enemy_strength)
                        ++audit253::counts[2];
                    if (split(partner.initial_enemy_strength) != split(partner.state.enemy_strength))
                        ++audit253::counts[3];
                }""")
    middle = replace(middle, "k, active);", "k, active && audit253::simultaneous());")
    state = state[:start] + middle + state[end:]
    state = replace(state, "            sync_sector_totals_from_subfronts(*st);", """
            if (n_sf == 2 && dir.mission == FrontMission::advance && dir.target >= 0) {
                const auto& second = st->sim_subfronts[static_cast<std::size_t>(1-pri_idx)];
                if (second.mission == FrontMission::advance && second.state.target_tile == dir.target) {
                    ++audit253::counts[13];
                    if (second.p_siege_capture > 0 && st->sim_subfronts[pri_idx].p_siege_capture > 0)
                        ++audit253::counts[14];
                }
            }
            sync_sector_totals_from_subfronts(*st);""")
    (folder / filename).write_text('#include "echo253.hpp"\n' + state, "utf8", newline="\n")
    filename = "theater_forward_model.cpp"
    model = (code / filename).read_text("utf8")
    model = replace(model, "    const int turns = same_order", """    auto& q = audit253::counts;
    ++q[4];
    if (same_order) {
        ++q[5];
        if (sector.order_march_turns != std::max(1, (line.state.best_target_distance+2)/3)) {
            ++q[6];
            if (line.mission == FrontMission::advance) ++q[7];
        }
        if (sector.order_naval_barrier) ++q[8];
        if (sector.order_stalled) ++q[9];
        if (line.mission == FrontMission::advance && line.state.target_tile>=0 &&
            std::int64_t{line.state.own_strength}+line.state.allied_strength/2>=30) {
            if (sector.order_naval_barrier) ++q[10];
            if (sector.order_stalled) ++q[11];
        }
    }
    const int turns = same_order""")
    model = replace(model,"    sector.order_naval_barrier = sector.land_own_strength",
                    "    ++audit253::counts[12];\n    sector.order_naval_barrier = sector.land_own_strength")
    model = replace(model,"                        ossf.mission = FrontMission::advance;", """
                        ++audit253::counts[15];
                        if (ossf.mission != FrontMission::advance) ++audit253::counts[16];
                        if (ossf.state.target_tile != push_to) ++audit253::counts[17];
                        if (ossf.state.target_tile < 0) ++audit253::counts[18];
                        if (ossf.state.target_tile != push_to && ossf.state.target_tile >= 0) ++audit253::counts[19];
                        ossf.mission = FrontMission::advance;""")
    (folder / filename).write_text('#include "echo253.hpp"\n' + model, "utf8", newline="\n")


    # Same engine after step one on both sides. Require a first-tick review
    # with an actual forward update in this observer.
    world = (source / "tools/playthrough.cpp").read_text("utf8")
    world = replace(world, "        ++steps;\n        if (trace) trace->step", r"""        ++steps;
        audit253::tick=steps;
        audit253::mask=steps==1?pulse253:0;
        if (trace) trace->step""")
    world = replace(world, "            if (trace) trace->ai_tick(tick,game.ai);", r"""            if(steps==1) {
                require(planning && audit253::counts[0]>0,"Expected review on the first decision");
                audit253::emit();
            }
            if (trace) trace->ai_tick(tick,game.ai);""")
    world = replace(world, '        if (mode == "resume-world") {', r"""        if (mode == "resume-world") {
            require(argc==10 && (std::string_view(argv[9])=="0" || std::string_view(argv[9])=="3"),"Need pulse 0/3");
            pulse253=*argv[9]-'0';
            argc=9;""")
    (folder / "pulse253.cpp").write_text('#include "echo253.hpp"\nstatic int pulse253=0;\n'+world, "utf8", newline="\n")


if __name__ == "__main__":
    emit(*map(Path, sys.argv[1:]))
