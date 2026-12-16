"""Add public passage and post-move diagnostics to the offline 231 observer.

Use observe227.py then observe231.py to create a fresh measurement directory.
Pass its path once. No measurements are returned to the action selector.
"""
from pathlib import Path
import sys

path = Path(sys.argv[1]) / "shadow231.inc"
text = path.read_text("utf8")
assert text == Path(__file__).with_name(path.name).read_text("utf8")


def edit(old, new):
    global text
    assert text.count(old) == 1
    text = text.replace(old, new)


edit(
    "const LocalClusterState& st) {\n    const auto& b=*ctx.board;",
    "const LocalClusterState& st, const CombatSnapshot* flags=nullptr) {\n    const auto& b=*ctx.board;",
)
edit(
    "            const bool bridge=",
    """            if(flags) {
                const auto& dest=flags->tiles[v];
                if((!sea || dest.construction) && dest.country &&
                        !countries_can_pass(*flags,ctx.country,*dest.country)) continue;
                if(!supply::permits_crossing(*flags,ctx.country,flags->tiles[u],dest,e))continue;
            }
            const bool bridge=""",
)
edit("    settle_theater_support(b,", """    auto fixed=forward(ctx,s1,&b);
    int moved=0,dead=0;
    for(int i=0;i<s1.friendly_count;++i){
        dead+=!s1.friendlies[i].alive;
        moved+=s1.friendlies[i].alive && s1.friendlies[i].tile_idx!=s1.friendlies[i].start_tile_idx;
    }
    for(int i=0;i<s1.enemy_count;++i)dead+=!s1.enemies[i].alive;
    settle_theater_support(b,""")
edit(
    "        if(!possible)expected.friendlies[f].max_movement=u.isolated_reset;",
    """        const bool open=projected.friendlies[f].max_movement==u.max_movement;
        if(!open)expected.friendlies[f].max_movement=u.isolated_reset;
        // Exact settlement on S1 with unrepresented changes frozen.
        // The public fixed graph adds permanent public flags on S1. A
        // positive result in that graph must survive the relaxation.
        require(possible || !open);
        require(open || fixed[id]>=1000);
        require(real.supply_cost<0 || fixed[id]<=real.supply_cost);
        require(open || (real.supply_cost<0 && projected.friendlies[f].max_movement==restored));
        audit227::row("right235",real.identity,id,moved,dead,int(possible),int(open),
                      fixed[id]<1000?fixed[id]:-1,real.supply_cost);""",
)
path.write_text(text, encoding="utf8", newline="\n")
