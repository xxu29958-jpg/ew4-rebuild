"""Make a standalone, one-choice counterfactual on the exact 06f202a input.
Only for the handover observer on copies. No plan or command is injected into a client.
"""

from pathlib import Path
import sys

here = Path(__file__).resolve().parent
source, out = map(Path, sys.argv[1:])
out.mkdir(parents=True)


def change(file, s, old, new):
    if s.count(old) != 1:
        raise ValueError((file, old))
    return s.replace(old, new)


def emit(name, s):
    with (out / name).open("x", encoding="utf8", newline="\n") as f:
        f.write(header + s)


header = """namespace option226 {
inline int slot, source, dest, attack, turn;
inline bool used;
}
"""
a = "ai_oep_tactics.cpp"
s = (source / "src/rules" / a).read_text("utf8")
old = "            return AiPlan{-1, lead_request.source, lead_request.source, -1, AiPlanKind::move_or_wait};"
s = change(
    a,
    s,
    old,
    """            // Only on the first request, and only after observing the
            // original result and all the usual comparisons.
            if (option226::turn==1 && !option226::used && option226::slot>0 &&
                lead_request.source==option226::source && option226::slot<ctx.action_counts[0]) {
                const auto& act=ctx.actions[0][option226::slot];
                auto alt=action_to_live_plan(ctx,position,definitions,country,vis,0,act);
                if (alt && alt->source==option226::source && alt->intermediate==option226::dest &&
                    alt->destination==option226::attack) {
                    option226::used=true;
                    return alt;
                }
            }
"""
    + old,
)
emit(a, s)
a = "ai_strategy.cpp"
s = (source / "src/rules" / a).read_text("utf8")
old = "    return select_ai_candidate(position,request->source,candidates);"
s = change(
    a,
    s,
    old,
    """    auto regular=select_ai_candidate(position,request->source,candidates);
    if (option226::turn==1 && !option226::used && option226::slot==-1 &&
        request->source==option226::source && regular.source==regular.intermediate &&
        regular.kind==AiPlanKind::move_or_wait) {
        std::vector<AiCandidate> choice;
        for (const auto& c:candidates) {
            if (c.first==option226::dest && c.second==option226::attack) choice.push_back(c);
        }
        if (!choice.empty()) {
            option226::used=true;
            return select_ai_candidate(position,request->source,choice);
        }
    }
    return regular;""",
)
emit(a, s)
a = "handover83.cpp"
s = (here / a).read_text("utf8")
s = change(a, s, "g.battle.round!=round || g.turn.prompt", "g.turn.prompt")
s = change(
    a,
    s,
    'require(++tick<=6000, "Unfinished handover");',
    """require(g.battle.round<=round+1 && ++tick<=6000,"Unfinished handover");
        option226::turn=tick;""",
)
s = change(
    a,
    s,
    "            decision_observer=nullptr;",
    """            decision_observer=nullptr;
            if (tick==1) require(option226::used && !w.reviewed && g.ai.submitted &&
                g.ai.submitted->source==option226::source && g.ai.submitted->target==option226::dest &&
                g.ai.submitted->kind==AiCommandKind::move,"no certified alternative");""",
)
s = change(
    a,
    s,
    '    require(queued==settled && !g.ai.submitted, "Unsettled submission");',
    """    require(queued==settled && !g.ai.submitted && !g.ai.followup && !rejected && option226::used,
            "Unsettled submission");""",
)
s = (
    s[: s.index("int main(")]
    + r"""int main(int argc,char**argv) try {
    static_assert(CandidateDecision::built);
    require(argc==11,"assets checkpoint unique-output original-end slot source dest attack seat target");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    option226::slot=std::stoi(argv[5]);
    option226::source=std::stoi(argv[6]);
    option226::dest=std::stoi(argv[7]);
    option226::attack=std::stoi(argv[8]);
    const int seat=std::stoi(argv[9]),target=std::stoi(argv[10]);
    play(defs,id,argv[2],argv[3],0,0);
    const auto read=[&](int i){
        return persistence::decode_game_save(tools::read_file(argv[i]),id,defs).state;
    };
    const auto start=read(2);
    const auto actor=at(start.position,defs,option226::source);
    require(start.turn.current_country==seat && actor.owner==seat && actor.id,"wrong source");
    for(int i:{4,3}) {
        const auto g=read(i);
        const auto& b=g.position;
        int x=-1;
        for (int t=0;t<int(b.tiles.size());++t) {
            if(b.tiles[t].unit && b.tiles[t].unit->identity==actor.id){
                require(x<0,"duplicate actor");
                x=t;
            }
        }
        const auto u=at(b,defs,x);
        const auto z=at(b,defs,target);
        const auto& funds=b.countries.at(seat).resources;
        std::cerr<<"CLOSE\t"<<i<<'\t'<<g.battle.round<<'\t'<<g.turn.current_country<<'\t'<<int(g.turn.prompt)
            <<'\t'<<actor.id<<'\t'<<x<<'\t'<<u.hp<<'\t'<<(x>=0?b.grid.distance(x,target):-1)
            <<'\t'<<b.tiles.at(target).country.value_or(-1)<<'\t'<<z.owner<<'\t'<<z.id<<'\t'<<z.hp
            <<'\t'<<funds.money<<'\t'<<funds.industry<<'\t'<<funds.food<<'\n';
        for (int t=0;t<int(b.tiles.size());++t) {
            if(!b.tiles[t].unit)continue;
            const auto w=at(b,defs,t);
            std::cerr<<"ENDUNIT\t"<<i<<'\t'<<t<<'\t'<<w.owner<<'\t'<<w.id<<'\t'<<w.hp<<'\n';
        }
    }
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
"""
)
emit("branch.cpp", s)
