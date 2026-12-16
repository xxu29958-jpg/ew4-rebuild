"""Install offline observations in a separate destination. Inputs are never modified."""

from pathlib import Path
import sys
import shutil

here = Path(__file__).resolve().parent
source, dest = map(Path, sys.argv[1:3])
dest.mkdir(parents=True)
shutil.copyfile(here / "inspect226.hpp", dest / "inspect226.hpp")


def install(source, out, steps):
    s = source.read_text("utf8")
    for old, new in steps:
        if s.count(old) != 1:
            raise ValueError((source, old, s.count(old)))
        s = s.replace(old, new)
    with (dest / out).open("x", encoding="utf8", newline="\n") as f:
        f.write('#include "inspect226.hpp"\n' + s)


def rule(name, steps):
    install(source / "src" / "rules" / name, name, steps)


rule(
    "ai_oep_tactics.cpp",
    [
        (
            "    if (!anchor_cls) return std::nullopt;",
            """    if (!anchor_cls) return std::nullopt;
    evidence226::row("T",country,lead_request.source,int(anchor_cls->tier),anchor_cls->criticality,
        anchor_cls->can_move,anchor_cls->can_attack,anchor_cls->is_garrison_reserved);""",
        ),
        (
            "    SplitMix64 rng{seed};",
            """    SplitMix64 rng{seed};
    evidence226::portfolio(ctx,"start");
    evidence226::row("G",ctx.directive_target,ctx.mission_weight,ctx.objective_idx>=0,
        ctx.initial_state.friendly_count,ctx.initial_state.enemy_count,ctx.root_potential.weight_sum);
    if(evidence226::tick){
        for(int j=0;j<ctx.initial_state.tile_count;++j) evidence226::row("L",evidence226::map(ctx,j));
    }""",
        ),
        (
            "        if (slot) *slot = {key, g};",
            """        evidence226::score(ctx,g,"screen");
        if (slot) *slot = {key, g};""",
        ),
        (
            "        if (scores) scores->remember(evaluation_key(ctx, pop[0], reply_identity), pop[0]);",
            """        evidence226::score(ctx,pop[0],"baseline");
        if (scores) scores->remember(evaluation_key(ctx, pop[0], reply_identity), pop[0]);""",
        ),
        (
            "        if (scores) scores->remember(evaluation_key(ctx, g, identity), g);",
            """        evidence226::score(ctx,g,"reply");
        if (scores) scores->remember(evaluation_key(ctx, g, identity), g);""",
        ),
        (
            "            deepen(g);\n            if (better(g, earlier))",
            """            deepen(g);
            evidence226::score(ctx,g,"middle");
            if (better(g, earlier))""",
        ),
        (
            "            deepen(fg);",
            """            deepen(fg);
            evidence226::score(ctx,fg,"final");""",
        ),
        (
            "        if (ctx.theater_rollout && earlier.rank_key > pop[0].rank_key)",
            """        evidence226::score(ctx,earlier,"protected");
        evidence226::score(ctx,pop[0],"leading");
        if (ctx.theater_rollout && earlier.rank_key > pop[0].rank_key)""",
        ),
        (
            "    const auto& surge = ctx.surge;",
            """    evidence226::portfolio(ctx,"finish");
    evidence226::score(ctx,best,"winner");
    const auto& surge = ctx.surge;""",
        ),
        (
            "        if (auto plan = action_to_live_plan(ctx, position, definitions, country, vis, u_slot, act)) {",
            """        evidence226::row("EXEC",int(u_slot),int(act.kind),evidence226::map(ctx,act.landing_idx));
        if (auto plan = action_to_live_plan(ctx, position, definitions, country, vis, u_slot, act)) {""",
        ),
    ],
)
rule(
    "ai_oep_clearance.cpp",
    [
        (
            "        entry = saved;",
            """        evidence226::row("SPARE",f,trial.index,evidence226::map(ctx,trial.action.landing_idx),
            scratch.friendlies[f].tile_idx==trial.action.landing_idx,g.ply1_score);
        entry = saved;""",
        ),
        (
            "        return g.rank_key;",
            """        evidence226::score(ctx,g,"spare",&trial.action,f);
        return g.rank_key;""",
        ),
    ],
)
rule(
    "ai_strategy.cpp",
    [
        (
            "        if (landing == -1) continue;",
            """        evidence226::row("LAND",country_id,best_target,target_distance,landing,nearest,compatible,compatible_distance,ordered);
        if (landing == -1) continue;""",
        ),
        (
            "        if (ordered && compatible < 0 && (!transport || sector_order)) continue;",
            """        evidence226::row("MARCH",country_id,best_target,landing,compatible,candidate.first,candidate.second,
            candidate.score,transport,sector_order,ordered && compatible < 0 && (!transport || sector_order));
        if (ordered && compatible < 0 && (!transport || sector_order)) continue;""",
        ),
        (
            "        candidates.insert(candidates.end(),generated.begin(),generated.end());",
            """        evidence226::row("GROUP",request->source,context.directive_target,int(category),generated.size());
        for(const auto& c:generated) evidence226::row("STRAT",int(category),c.first,c.second,c.score);
        candidates.insert(candidates.end(),generated.begin(),generated.end());""",
        ),
        (
            "    return select_ai_candidate(position,request->source,candidates);",
            """    auto selected=select_ai_candidate(position,request->source,candidates);
    evidence226::row("SELECT",selected.source,selected.intermediate,selected.destination,int(selected.kind));
    return selected;""",
        ),
    ],
)
install(
    here / "handover83.cpp",
    "handover.cpp",
    [
        (
            "    void oep_decision(const OepDecisionTelemetry& d) override { oep = d.outcome; }",
            """    void oep_decision(const OepDecisionTelemetry& d) override {
        oep=d.outcome;
        evidence226::row("O",oep,d.anchor_tile,d.anchor_unit_id,d.sector,d.directive_target,int(d.directive_mission),
            d.anchor_is_assigned_reserve,d.tier,d.cluster_friendlies,d.cluster_enemies,d.non_wait_actions,
            d.chosen_unit_tile,d.baseline_score,d.best_ply1_score,d.best_ply2_delta,d.best_total_score);
    }""",
        ),
        (
            "            ++legal;",
            """            ++legal;
            if(evidence226::tick && target>=0) {
                require(is_tile_directly_visible(b,vis,t),"non-visible stop");
                evidence226::row("M",t,b.grid.distance(t,target),march_leaves_directive(b,seat,from,t,target,
                            defs.ai_ablation.operator_trial.coord_handoff(seat)));
            }""",
        ),
        (
            "        if (from != anchor || actor.movement <= 0) return;",
            """        if(evidence226::tick){
            evidence226::row("B",seat,from,unit,int(actor.movement),int(actor.behavior),sector,mission,target,role,reserve,
                has_tactical_reserve_assignment(b,defs,seat,from),planner,via,int(actor.turns_isolated));
        }
        if (from != anchor || actor.movement <= 0) return;""",
        ),
        (
            "        if (tick==first_cut || tick==last_cut) {",
            """        evidence226::tick=(tick==first_cut || tick==last_cut)?tick:0;
        if (tick==first_cut || tick==last_cut) {""",
        ),
    ],
)
