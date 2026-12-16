"""Build instrumentation copies, independent of the source tree."""

import sys
import shutil
from pathlib import Path

here = Path(__file__).resolve().parent
source, dest = map(Path, sys.argv[1:])


def edit(s, old, new):
    if s.count(old) != 1:
        raise ValueError((old, s.count(old)))
    return s.replace(old, new)


def after(s, marker, t):
    return edit(s, marker, marker + "\n" + t)


def before(s, marker, t):
    return edit(s, marker, t + "\n" + marker)


def emit(name, text):
    with (dest / name).open("x", encoding="utf8", newline="\n") as out:
        out.write(text)


shutil.copyfile(here / "observe227.inc", dest / "observe227.inc")
s = (here / "parents52-capture.cpp").read_text("utf8")
s = before(s, "int main(int argc,char**argv)try{", '#include "observe227.inc"\nstd::string label227;')
s = after(s, "        Record52 record;", "        audit227::begin(key);")
s = after(s, "        const auto& t=record.t;", "        audit227::end();")
emit("sample.cpp", s)
s = (source / "src/rules/ai_oep_tactics.cpp").read_text("utf8")
newer = "reviews->finish(" in s
s = before(s, "namespace ew4::rules {", '#include "observe227.inc"')
s = before(
    s,
    "    unsigned saved_first = 0;",
    r"""    audit227::Witness reference;
    if (!reclaim || flex_disabled) throw std::logic_error("expected full configuration");
    const auto trace=[&](const char* tag,const auto& g){audit227::record(ctx,g,tag);};
    const auto request=[&](const char* tag,const OepGenome& g) {
        trace(tag,g);
        if(!g.has_ply2 && !g.has_ply3) reference.calls.push_back(g);
    };
    audit227::row("start",country,lead_request.source,seed,n_units,pop_size,
                  ctx.root_potential.weight_sum,ctx.surge.entry_action);
    for (int j=0;j<n_units;++j) {
        const auto world=[&](int id){return id<0?-1:ctx.initial_state.tiles[id].world_tile;};
        for (int a=0;a<ctx.action_counts[j];++a) {
            const auto& act=ctx.actions[j][a];
            audit227::row("menu",j,a,ctx.friendly_world_tiles[j],int(act.kind),world(act.landing_idx),
                          world(act.target_idx),act.requires_vacant_landing,act.prior_score,act.surge_entry);
        }
    }""",
)
s = before(s, "                ++saved_first;", '                trace("hit",g);')
s = after(s, "        if (slot) *slot = {key, g};", '        trace("first",g);')
s = after(s, "    eval_ply1(pop[0]);", '    request("base",pop[0]);')
s = after(s, "    const int baseline_total_score = pop[0].total_score;", '    trace("startdeep",pop[0]);')
s = after(
    s,
    "        evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics, response_cache);",
    '        trace(previous.reused() ? "same" : "fresh",g);',
)
s = after(
    s, "            evaluated[static_cast<std::size_t>(eval_cnt++)] = &g;", '            request("mid",g);'
)
s = after(s, "            deepen(g);", '            trace("feedback",g);')
s = after(
    s,
    "                         reply_identity, parents, copied, pool);",
    """        for (auto& p:parents) {
            audit227::row("rank",p.rank,p.genome->signature);
        }""",
)
s = after(
    s,
    "    search::evolve<OepParent>(pop, schedule, rng, better, review, rank, breed);",
    """    audit227::row("bred",rng.state);
    for(int i=0;i<pop_size;++i) trace("pool",pop[i]);""",
)
s = before(
    s,
    "        if (deferred)\n            original_calls",
    """        for(int i=0;i<fin_count;++i)
            request(i<ordinary_finalists?"ordinary":"protected",finalists[i]);""",
)
s = after(
    s,
    "            fin_count = filled.kept;",
    """            for (int x=fin_count-filled.added;x<fin_count;++x)request("refill",finalists[x]);""",
)
s = after(s, "            deepen(fg);", '            trace("final",fg);')
s = before(s, "                deepen(extra);", '                request("defer",extra);')
s = before(
    s, "                evaluate_reply(extra, OepIdentity::reply);", '                request("fold",extra);'
)
s = after(
    s,
    "        if (ctx.theater_rollout && earlier.rank_key > pop[0].rank_key) pop[0] = earlier;",
    """        trace("primary",pop[0]);
        for (int x=0;x<scores->count;++x) trace("paid",scores->deep[x].result);
        reference.check(ctx,*scores);
        audit227::row("prior",rng.state,saved_first,previous.complete_reuses());""",
)
if newer:
    s = before(
        s, "            for (int i = 0; i < scores->count; ++i) {", '            trace("ready",pop[0]);'
    )
    s = after(
        s,
        "                evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);",
        '                trace("additional",g);',
    )
else:
    s = after(
        s,
        "            review_vacant_moves(ctx, vis, saved_first, previous.complete_reuses(), pop[0], scratch_s1, diagnostics);",
        '        trace("ready",pop[0]);',
    )
s = after(
    s,
    "    const OepGenome& best = selected_fixture_seed ? *selected_fixture_seed : pop[0];",
    '    trace("winner",best);\n    audit227::row("random",rng.state);',
)
emit("tactics.cpp", s)
s = (source / "src/rules/ai_oep_clearance.cpp").read_text("utf8")
s = before(s, "namespace ew4::rules::oep_detail {", '#include "observe227.inc"')
s = after(
    s,
    "        entry = saved;",
    '        audit227::row("change",trial.actor,trial.index,trial.action.landing_idx+0,g.ply1_score);',
)
s = after(
    s,
    "        evaluate_flexible_horizon(ctx, g, scratch, true, diagnostics);",
    '        audit227::record(ctx,g,"outside");',
)
s = after(s, "    incumbent = best->proposal;", '    audit227::record(ctx,incumbent,"changed");')
emit("clearance.cpp", s)
