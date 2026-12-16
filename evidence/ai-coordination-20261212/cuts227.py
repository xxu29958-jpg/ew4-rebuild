"""Record one AI seat, from an already started game. Can also finish that
same handover for an offline comparison. Stops before player input."""

from pathlib import Path
import sys

s = (Path(__file__).parent / "handover83.cpp").read_text("utf8")


def change(a, b):
    global s
    if s.count(a) != 1:
        raise ValueError(a)
    s = s.replace(a, b)


change("void play(const CombatDefinitions&", "bool one_seat=true;\nvoid play(const CombatDefinitions&")
change(
    "    const int stop_after=static_cast<int>(b.countries.size())-1;",
    "    const int initial_seat=g.turn.current_country;",
)
change(
    "        if (g.turn.current_country>stop_after) {",
    "        if (one_seat && g.turn.current_country!=initial_seat) {",
)
change(
    "        if (g.battle.round!=round || g.turn.prompt==TurnPrompt::round_notice)",
    "        if (g.turn.prompt==TurnPrompt::round_notice)",
)
change(
    '        require(++tick<=6000, "Unfinished handover");',
    '        require(++tick<=6000 && g.battle.round<=round+1, "Unfinished handover");',
)
change(
    "        const auto pending=g.ai.submitted;",
    """        std::optional<runtime::GameState> root;
        if (one_seat && !g.ai.submitted && g.turn.prompt==TurnPrompt::none) root=g;
        const auto pending=g.ai.submitted;""",
)
i = s.index("        if (tick<=2 &&")
j = s.index("        const bool acted=", i)
s = (
    s[:i]
    + r"""        if (one_seat && root && (w.oep=="oep_explicit_wait" || w.oep=="oep_accepted" ||
                                  w.oep=="oep_wait_fallback")) {
            const auto data=persistence::encode_game_save(*root,original.generation,defs,original.viewport);
            require(persistence::decode_game_save(data,content,defs).state==*root,"Cut changed");
            const fs::path slice=output.parent_path()/("decision-"+std::to_string(tick)+".ew4save");
            require(!fs::exists(slice),"Duplicate cut");
            std::ofstream f(slice,std::ios::binary);
            f.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()));
            require(bool(f),"Cut write failed");
        }
"""
    + s[j:]
)
change(
    '    require(queued==settled && !g.ai.submitted, "Unsettled submission");',
    '    require(queued==settled && !g.ai.submitted && !g.ai.followup && !rejected, "Unsettled submission");',
)
s = (
    s[: s.index("int main(")]
    + r"""int main(int argc,char**argv) try {
    require(argc==5,"assets checkpoint output seat|handover");
    static_assert(CandidateDecision::built);
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    one_seat=std::string(argv[4])=="seat";
    require(one_seat || std::string(argv[4])=="handover","mode");
    play(defs,id,argv[2],argv[3],0,0);
} catch(const std::exception& e){ std::cerr<<e.what()<<'\n';return 1; }
"""
)
with Path(sys.argv[1]).open("x", encoding="utf8", newline="\n") as f:
    f.write(s)
