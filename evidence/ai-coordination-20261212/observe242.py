"""Stop at the actual post-vacancy plan. Save only copies in a new study directory."""
from pathlib import Path
from hashlib import sha256
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from make145 import edit

entry, dest = map(Path,sys.argv[1:])
code = entry.read_text(encoding="utf8")
if sha256(code.encode()).hexdigest() != "e0d9f4ce4a91221e438c460174ddcb480a15561ebd92bf31a0c755ef76d43660":
    raise ValueError("expected the 239 playback")
code = edit(code,"int measured_step = 0;",r"""int measured_step = 0, planning_step{}, watched_city{};
void relief_check(const runtime::GameState& game,const CombatDefinitions& defs,bool before) {
    const auto& b=game.position;
    const int cid=game.turn.current_country;
    CandidateDecision scope(cid,true);
    const auto visible=compute_theater_visibility(b,defs,cid);
    const auto guard=assign_city_guard(b,defs,cid,watched_city,true,0,visible);
    const auto& tile=b.tiles.at(watched_city);
    const auto target=guard.relief;
    const auto& u=target<0?tile.unit:b.tiles.at(target).unit;
    const int sector=site_sector(b,watched_city);
    std::cerr<<"H\t"<<before<<'\t'<<game.battle.round<<'\t'<<cid<<'\t'<<sector<<'\t'<<watched_city<<'\t'
             <<tile.construction->type<<'\t'<<tile.construction->level<<'\t'<<guard.holder<<'\t'
             <<(tile.unit?tile.unit->strength:-1)<<'\t'<<target<<'\t'<<(u?u->identity:0)<<'\t'
             <<objective_value(tile)<<'\t'<<threatened_objective(b,defs,cid,watched_city,true,visible)<<'\t'
             <<city_entry_threatened(b,defs,watched_city,visible)<<'\t'<<int(visible[watched_city])<<'\n';
    if (target>=0) {
        auto check=query_movement(b,defs,target,{cid,true,-1,visible,MovementVisibilityMode::restrict_to_visible});
        const auto named=relieve_besieged_city(b,defs,cid,watched_city,{0,0,b.grid.width,b.grid.height},u->identity,visible);
        std::cerr<<"X\t"<<before<<'\t'<<check.path_to(watched_city).size()<<'\t'
                 <<std::count(check.destinations.begin(),check.destinations.end(),watched_city)<<'\t'
                 <<bool(named)<<'\t'<<u->movement<<'\t'<<u->strength<<'\t'<<u->maximum_strength<<'\n';
    }
}""")
at = '        if (mode == "resume-world") {'
code = edit(code,at,at+"""
            require(argc==11,"need a planning step and target tile");
            planning_step=std::stoi(argv[9]);
            watched_city=std::stoi(argv[10]);
            argc=9;""")
at="            const auto tick = runtime::advance_computer_play(game, catalog.definitions,"
code = edit(code,at,"""            if (steps==planning_step) {
                require(record && planning,"wrong tick");
                record->checkpoint(game,catalog.definitions,"before.ew4save");
            }
            if (steps==planning_step+1) {
                require(record && !planning && game.ai.submitted->source==watched_city,"wrong command");
                record->checkpoint(game,catalog.definitions,"pending.ew4save");
                relief_check(game,catalog.definitions,true);
            }
"""+at)
at="            if (trace) trace->ai_tick(tick,game.ai);"
code = edit(code,at,r"""            if (steps==planning_step+1) {
                record->checkpoint(game,catalog.definitions,"after.ew4save");
                relief_check(game,catalog.definitions,false);
            }
            if (steps==planning_step+2) {
                record->checkpoint(game,catalog.definitions,"next.ew4save");
                std::cerr<<"F\t"<<(game.ai.submitted?game.ai.submitted->source:-1)<<'\t'
                         <<(game.ai.submitted?game.ai.submitted->target:-1)<<'\n';
                return;
            }
""" + at)
with dest.open("x",encoding="utf8",newline="\n") as f:
    f.write(code)
