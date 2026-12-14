"""Prepare a read-only OEP observer using the prior challenge client sampler."""
from hashlib import sha256
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Run without -O")
repo, sampler, out = map(Path, sys.argv[1:])
assert sha256(sampler.read_bytes()).hexdigest() == "770d615f9c6fa0dfa983eea8466dab6ba18b72ab1883940695e56fc2c31acc27"
src = sampler.read_text(encoding="utf8")


def put(needle, new):
    global src
    assert src.count(needle) == 1, needle
    src = src.replace(needle, new)


def cut(start, end, new):
    global src
    a = src.index(start)
    b = src.index(end, a)
    src = src[:a] + new + src[b:]


def write(file):
    with (out / file).open("x", encoding="utf8", newline="\n") as f:
        f.write(src)


put("static int step53 = 0;", "int watch65 = 0;\nstatic int step53 = 0;")
cut("    require(g.turn.prompt==TurnPrompt::none", '    std::cout << "tick', r"""
    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.battle.player_won &&
        !g.ai.followup && round==2 && g.turn.current_country==25 && computer_turn(b,25) &&
        candidate_theater_policy(b,g.battle,AiPolicy::enhanced), "Expected 419 checkpoint");
""")
put("    int tick=0, queued=", "    int tick=418, queued=")
put("        if (last_cut && tick==last_cut) return;", r"""
        if (tick==429) {reason="after_wait";break;}
        require(g.turn.current_country==25 && g.battle.round==2, "Seat changed");
""")
cut("        step53 = tick;", "        const auto pending", "        watch65 = step53 = tick;\n")
cut("        if (w.reviewed && root53)", "        reviews+=w.reviewed;", "")
put("if (tick==first_cut || tick==last_cut)", "if (tick==first_cut || tick==last_cut || tick==428 || tick==429)")
write("position65.cpp")

src = (repo / "src/rules/ai_oep_tactics.cpp").read_text(encoding="utf8")
put("namespace ew4::rules {", '#include <iostream>\nextern int watch65;\nnamespace ew4::rules {')
put("    // Seeded doctrinal", r"""
    const auto world65 = [&](int idx) { return idx < 0 ? -1 : ctx.initial_state.tiles.at(idx).world_tile; };
    const auto sample65 = [&](const char* where, const OepGenome& g) {
        std::cerr << "SCORE\t" << watch65 << '\t' << where << '\t' << g.ply1_score << '\t'
                  << g.ply2_delta << '\t' << g.ply3_gain << '\t' << g.total_score << '\t'
                  << g.rank_key << '\t' << g.has_ply2 << '\t' << g.has_ply3 << '\t' << g.potential_delta;
        for (int i=0; i<n_units; ++i) {
            int u=g.order[i];
            std::cerr << (i?',':'\t') << u << ':' << int(g.action_idx[u]) << ':' << int(g.blitz_idx[u]);
        }
        std::cerr << '\n';
    };
    std::cerr << "CLUSTER\t" << watch65 << '\t' << lead_request.source << '\t' << n_units << '\t'
              << ctx.initial_state.enemy_count << '\t' << ctx.initial_state.spent_friendly_count << '\t'
              << (order?order->target:-1) << '\t' << world65(ctx.objective_idx) << '\t'
              << ctx.mission_weight << '\t' << ctx.root_potential.weight_sum << '\t'
              << pop_size << '\t' << complete_population << '\t' << seed << '\n';
    for (int u=0;u<n_units;++u) {
        const int tile=ctx.friendly_world_tiles[u];
        const auto& unit=*position.tiles.at(tile).unit;
        std::cerr << "UNIT\t" << watch65 << '\t' << u << '\t' << tile << '\t' << unit.identity
                  << '\t' << unit.strength << '\t' << unit.movement << '\t' << ctx.action_counts[u]
                  << '\t' << ctx.blitz_counts[u] << '\t' << ctx.friendly_can_wait[u] << '\n';
        for (int a=0;a<ctx.action_counts[u];++a) {
            const auto& ac=ctx.actions[u][a];
            const bool live=bool(action_to_live_plan(ctx,position,definitions,country,vis,u,ac));
            std::cerr << "OPTION\t" << watch65 << '\t' << u << '\t' << a << '\t' << int(ac.kind)
                      << '\t' << world65(ac.landing_idx) << '\t' << world65(ac.target_idx) << '\t'
                      << ac.prior_score << '\t' << ac.requires_vacant_landing << '\t' << ac.is_retreat
                      << '\t' << ac.is_objective_capture << '\t' << live << '\n';
        }
        if (u==0 && (watch65==429 || watch65==428)) {
            const auto m=query_movement(position,definitions,tile,{country,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
            for (int t:m.destinations) {
                if (t==tile || position.tiles.at(t).unit) continue;
                std::cerr << "MOVE\t" << watch65 << '\t' << t << '\t'
                          << (order?position.grid.distance(t,order->target):-1) << '\n';
            }
        }
    }

    // Seeded doctrinal""")
put("    const int baseline_total_score", '    sample65("baseline",pop[0]);\n    const int baseline_total_score')
put("        evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);",
    '        evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);\n        sample65("reply",g);')
put("    const auto& surge = ctx.surge;", r"""
    sample65("selected",best);
    if (watch65==429 || watch65==428) {
        // Conditional alternatives are evaluated on fresh local states after selection.
        // Keep the same order and all other actions. Do not submit any of them.
        for (int a=0;a<ctx.action_counts[0];++a) {
            auto alt=best;
            alt.action_idx[0]=static_cast<std::int8_t>(a);
            alt.signature=compute_genome_signature(alt,n_units);
            LocalClusterState one{};
            const auto metrics=simulate_ply1_genome(ctx,alt,one);
            alt.ply1_score=metrics.score;
            evaluate_flexible_horizon(ctx,alt,one,!flex_disabled,nullptr);
            sample65("conditional",alt);
            auto two=one;
            if (alt.has_ply2 && simulate_ply2_opponent_turn(ctx,one,two)!=alt.ply2_delta)
                throw std::runtime_error("Unstable opponent response");
            const auto& before=ctx.initial_state.friendlies[0];
            std::cerr << "ENDPOINT\t" << watch65 << '\t' << a << '\t' << metrics.illegal_wait_degrades << '\t'
                      << world65(one.friendlies[0].tile_idx) << '\t' << before.strength << '\t'
                      << one.friendlies[0].strength << '\t' << two.friendlies[0].strength << '\n';
        }
    }
    const auto& surge = ctx.surge;""")
write("tactics65.cpp")
