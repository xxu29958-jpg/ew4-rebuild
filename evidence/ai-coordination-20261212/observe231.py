"""Extend observe227.py in a scratch tree. Record only real continuations.
The second reachability call is an offline question, never returned to OEP.
"""

import sys
from pathlib import Path

source, src, out = map(Path, sys.argv[1:])
out.mkdir()


def read(p):
    return p.read_text("utf8")


def put(f, text):
    with (out / f).open("x", encoding="utf8", newline="\n") as g:
        g.write(text)


def edit(s, a, b):
    assert s.count(a) == 1, a
    return s.replace(a, b)


for f in ("clearance.cpp", "sample.cpp"):
    put(f, read(src / f))
t = read(src / "tactics.cpp")
t = edit(t, "        reference.check(ctx,*scores);", "        (void)reference;")
t = edit(
    t,
    "    audit227::Witness reference;",
    r"""    audit227::Witness reference;
    audit227::sight=vis;
    audit227::plies=0;
    const auto actor=[&](int role,int slot,const SimUnit& u){
        const int tile=ctx.initial_state.tiles[u.tile_idx].world_tile;
        const auto& current=position.tiles[tile].unit.value();
        audit227::row("actor",role,slot,tile,current.identity,current.supply_cost,current.turns_isolated,
                     int(u.max_movement),int(u.movement));
    };
    for(int j=0;j<n_units;++j)actor(1,j,ctx.initial_state.friendlies[j]);
    for(int j=0;j<ctx.initial_state.spent_friendly_count;++j)actor(3,j,ctx.initial_state.spent_friendlies[j]);""",
)
put("tactics.cpp", t)
t = (
    read(src / "observe227.inc")
    + r"""
namespace audit227 {
inline std::span<const std::uint8_t> sight;
inline int plies=0;
inline const LocalClusterState* first=nullptr;
}
"""
)
put("observe227.inc", t)
s = read(source / "src/rules/ai_oep_rollout.cpp")
s = '#include "observe227.inc"\n#include "rules/unit_turn.hpp"\n' + s
a = "                if (!ply3_has_continuation_opportunity(ctx, next)) return {};"
s = edit(
    s,
    a,
    a
    + r"""
                audit227::record(ctx,g,"about");
                audit227::first=&s1;
                audit227::row("forecast",++audit227::plies,int(s1.friendly_count),int(next.friendly_count));""",
)
head, tail = s.split("    int ply3_breaches = 0;")
a = "        if (best_kind == OepActionKind::move_only) {"
tail = edit(
    tail,
    a,
    r"""        if (fu.turns_isolated>0) {
            const auto& state=*audit227::first;
            const auto tile=[&](int x){return x<0?-1:state.tiles[x].world_tile;};
            const int place=tile(state.friendlies[fslot].tile_idx);
            const int start=tile(fu.start_tile_idx);
            if (place<0 || tile(orig_idx)!=place || start<0) std::terminate();
            auto current=ctx.board->tiles.at(start).unit.value();
            current.turns_isolated=std::min(current.turns_isolated+1,4);
            const int off=refreshed_movement(current,*ctx.defs);
            const int on=supplied_movement(current,*ctx.defs);
            const bool active=fu.movement>0 && !fu.is_garrison_reserved;
            auto range=[&](int allowance){
                auto actor=fu;
                actor.movement=static_cast<std::int16_t>(allowance);
                std::array<std::int8_t,kMaxClusterTiles> out{};
                int n=active?sim_reachable_vacant_tiles(ctx,s3,actor,1,out):0;
                std::vector<int> ids;
                for(int j=0;j<n;++j)ids.push_back(tile(out[j]));
                return ids;
            };
            const auto high=range(on),low=range(off);
            const auto in=[](const auto& ids,int id){ return std::ranges::find(ids,id)!=ids.end(); };
            const int landing=tile(best_land);
            audit227::row("future",audit227::plies,int(fslot),start,current.identity,int(fu.turns_isolated),
                          place,on,off,int(fu.movement),int(active),int(best_kind),landing,tile(best_tgt),best_sc,
                          high.size(),low.size(),int(high!=low),int(in(high,landing)),int(in(low,landing)),
                          int(fu.transported),int(s3.tiles[orig_idx].terrain_id==1));
        }
"""
    + a,
)
s = head + "    int ply3_breaches = 0;" + tail
if "prepare_opponent_state(ctx, s1, s2, memo);" in s:
    put("shadow231.inc", read(Path(__file__).with_name("shadow231.inc")))
    s = '#include <chrono>\n' + s
    s = edit(s, "namespace ew4::rules::oep_detail {",
             '#include "shadow231.inc"\nnamespace ew4::rules::oep_detail {')
    s = edit(s, "    prepare_opponent_state(ctx, s1, s2, memo);", """
    const auto started=std::chrono::steady_clock::now();
    prepare_opponent_state(ctx, s1, s2, memo);
    audit231::audit(ctx,s1,s2,std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now()-started).count());""")
    s = edit(s, "                return simulate_ply2_opponent_turn(ctx, first, next, previous ? &previous->supply : nullptr);",
             """                audit227::record(ctx,g,"branch231");
                return simulate_ply2_opponent_turn(ctx, first, next, previous ? &previous->supply : nullptr);""")
put("rollout.cpp", s)
