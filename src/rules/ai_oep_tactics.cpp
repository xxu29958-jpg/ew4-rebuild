#include "rules/decision_observer.hpp"
#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/damage_formula.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_surge_entry.hpp"
#include "rules/unit_turn.hpp"
#include "search/deferred_reviews.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ew4::rules {
using namespace oep_detail;

std::optional<AiPlan> plan_oep_tactical_action(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    const BattleRulesContext& battle,
    int country,
    AiSearchBounds bounds,
    const AiUnitRequest& lead_request,
    const FrontOrder* order,
    std::span<const std::uint8_t> visible,
    const TheaterBeliefState* belief,
    OepClusterDiagnostics* diagnostics,
    const OepClusterConfig& config) {
    if (diagnostics) *diagnostics = OepClusterDiagnostics{};
    if (definitions.ai_ablation.oep_tactics_disabled(country)) return std::nullopt;
    if (!position.countries.contains(country)) return std::nullopt;
    if (!commands_unit(position, country, lead_request.source)) return std::nullopt;

    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }

    if (!vis.empty() && vis.size() != position.tiles.size()) return std::nullopt;
    const bool asym_disabled = definitions.ai_ablation.asymmetric_abstraction_disabled(country);
    const bool flex_disabled = definitions.ai_ablation.flexible_horizon_disabled(country);

    // Single tactical board scan reused by both A3N tiering and cluster extraction!
    const auto scan = scan_board_tactically(position, definitions, country, bounds, vis, belief);
    const auto tiers = classify_unit_tiers_with_scan(position, definitions, country, bounds, order, vis, scan);
    int n_piv = 0, n_act = 0, n_rou = 0;
    const UnitTierClassification* anchor_cls = nullptr;
    for (const auto& t : tiers) {
        if (t.tier == UnitAbstractionTier::pivotal) ++n_piv;
        else if (t.tier == UnitAbstractionTier::active) ++n_act;
        else ++n_rou;
        if (t.tile == lead_request.source) anchor_cls = &t;
    }
    if (diagnostics) {
        diagnostics->used_asymmetric_abstraction = !asym_disabled;
        diagnostics->anchor_tile = lead_request.source;
        diagnostics->pivotal_units = n_piv;
        diagnostics->active_units = n_act;
        diagnostics->routine_units = n_rou;
    }
    if (!anchor_cls) return std::nullopt;

    const auto emit_oep_telemetry = [&](const char* outcome, const ClusterContext* c_ptr,
                                        const OepGenome* best_ptr, int base_sc, int non_wait_cnt,
                                        int chosen_tile) {
        if (!decision_observer) return;
        OepDecisionTelemetry tel;
        tel.country = country;
        tel.anchor_tile = lead_request.source;
        const auto& acell = position.tiles[static_cast<std::size_t>(lead_request.source)];
        tel.anchor_unit_id = acell.unit ? acell.unit->identity : 0;
        tel.sector = order ? order->sector : -1;
        tel.directive_target = order ? order->target : -1;
        tel.directive_mission = order ? order->mission : FrontMission::advance;
        tel.anchor_is_assigned_reserve =
            has_tactical_reserve_assignment(position, definitions, country, lead_request.source);
        tel.outcome = outcome;
        tel.tier = anchor_cls->tier == UnitAbstractionTier::pivotal
                       ? 2
                       : (anchor_cls->tier == UnitAbstractionTier::active ? 1 : 0);
        if (c_ptr) {
            tel.mission_weight = c_ptr->mission_weight;
            tel.objective_in_cluster = (c_ptr->objective_idx >= 0);
            tel.cluster_friendlies = c_ptr->initial_state.friendly_count;
            tel.cluster_enemies = c_ptr->initial_state.enemy_count;
        }
        tel.non_wait_actions = non_wait_cnt;
        tel.chosen_unit_tile = chosen_tile;
        if (chosen_tile >= 0 && static_cast<std::size_t>(chosen_tile) < position.tiles.size() &&
            position.tiles[static_cast<std::size_t>(chosen_tile)].unit) {
            tel.chosen_unit_id = position.tiles[static_cast<std::size_t>(chosen_tile)].unit->identity;
        }
        tel.baseline_score = base_sc;
        if (best_ptr) {
            tel.best_ply1_score = best_ptr->ply1_score;
            tel.best_ply2_delta = best_ptr->ply2_delta;
            tel.best_total_score = best_ptr->total_score;
        }
        decision_observer->oep_decision(tel);
    };

    bool anchor_is_bound_surge_role = false;
    if (order && definitions.ai_ablation.operator_trial.surge(country) &&
        position.countries.at(country).front.reserve_unit != 0) {
        if (auto binding = selected_surge({position, definitions, country, battle.round, vis});
            binding && binding->sector == order->sector && binding->target == order->target) {
            const auto& cell = position.tiles[static_cast<std::size_t>(lead_request.source)];
            if (cell.unit &&
                (cell.unit->identity == binding->vanguard || cell.unit->identity == binding->reserve ||
                 (binding->prep && cell.unit->identity == binding->prep))) {
                anchor_is_bound_surge_role = true;
            }
        }
    }

    // Immediate zero-overhead bypass for Routine units under A3N (unless bound as an active surge role).
    if (!asym_disabled && !anchor_is_bound_surge_role && anchor_cls->tier == UnitAbstractionTier::routine) {
        if (decision_observer) decision_observer->routine_bypass();
        emit_oep_telemetry("routine_bypass", nullptr, nullptr, 0, 0, -1);
        if (diagnostics) diagnostics->bypassed_as_routine = true;
        return std::nullopt;
    }

    // Active units only run OEP when coupled to a Pivotal peer, engaging a cluster threat, or bound in an active surge.
    if (!asym_disabled && !anchor_is_bound_surge_role && anchor_cls->tier == UnitAbstractionTier::active) {
        bool coupled_to_pivotal = false;
        for (const auto& t : tiers) {
            if (t.tier == UnitAbstractionTier::pivotal &&
                position.grid.distance(anchor_cls->tile, t.tile) <= 4) {
                coupled_to_pivotal = true;
                break;
            }
        }
        if (!coupled_to_pivotal) {
            emit_oep_telemetry("active_uncoupled", nullptr, nullptr, 0, 0, -1);
            return std::nullopt;
        }
    }

    // Build L1-resident stack-allocated ClusterContext.
    ClusterContext ctx{};
    if (!build_cluster_context(position, definitions, country, bounds, order, vis, scan, tiers,
                               lead_request.source, asym_disabled, config, ctx)) {
        emit_oep_telemetry("no_cluster_context", &ctx, nullptr, 0, 0, -1);
        return std::nullopt;
    }

    const int n_units = ctx.initial_state.friendly_count;
    bool has_any_non_wait = false;
    bool amph_cluster = false;
    for (int f = 0; f < n_units; ++f) {
        if (ctx.action_counts[static_cast<std::size_t>(f)] > 1) has_any_non_wait = true;
        if (ctx.friendly_amphibious[static_cast<std::size_t>(f)]) amph_cluster = true;
    }
    if (!has_any_non_wait) {
        emit_oep_telemetry("no_non_wait", &ctx, nullptr, 0, 0, -1);
        return std::nullopt;
    }

    if (definitions.ai_ablation.operator_trial.use_wavefront(country))
        build_root_potential(ctx, position, definitions, battle.round, order, vis, belief);
    if (definitions.ai_ablation.operator_trial.surge(country))
        prepare_surge_seed(ctx, position, definitions, battle.round, order, vis, config);
    const std::uint64_t seed = compute_oep_seed(ctx, battle.round);
    SplitMix64 rng{seed};

    if (diagnostics) {
        diagnostics->ran_oep = true;
        diagnostics->amphibious_cluster = amph_cluster;
        diagnostics->cluster_friendly_count = ctx.initial_state.friendly_count;
        diagnostics->cluster_enemy_count = ctx.initial_state.enemy_count;
        diagnostics->cluster_tile_count = ctx.initial_state.tile_count;
        diagnostics->seed_hash = seed;
    }

    // -------------------------------------------------------------------------
    // Paper #4: Cluster-Scoped Online Evolutionary Planning (P = 12, G = 5, E = 4)
    // -------------------------------------------------------------------------
    const int capacity = std::clamp(config.population_size, 4, 24);
    // A single actor with no follow-up has exactly one genome per action.
    // Cover them once when they fit, retaining the same reply and final budgets.
    const bool complete_population = ctx.theater_rollout && n_units == 1 && ctx.blitz_counts[0] == 1 &&
                                     ctx.surge.entry_action < 0 && ctx.action_counts[0] <= capacity;
    const int pop_size = complete_population ? ctx.action_counts[0] : capacity;
    const int gens = std::clamp(config.generations, 1, 12);
    const int elites = std::clamp(config.elite_count, 1, pop_size / 2);
    const int parent_pool = std::max(2, pop_size / 2); // 50% tournament survival

    std::array<OepGenome, 24> pop{};
    LocalClusterState scratch_s1{};
    std::optional<OepGenome> selected_fixture_seed;

    const auto trial = definitions.ai_ablation.operator_trial.oep_reuse(country);
    const bool reclaim = ctx.theater_rollout && !trial.has_value();
    const bool propagate = trial == 2 || trial == 4;
    const bool diverse_final = reclaim || trial == 3 || trial == 4;
    const bool merge_followups = reclaim && std::any_of(ctx.blitz_counts.begin(), ctx.blitz_counts.begin() + n_units,
                                                   [](int count) { return count > 1; });
    const auto action_identity = merge_followups ? OepIdentity::simulation : OepIdentity::active_orders;
    const auto reply_identity = propagate ? OepIdentity::genome : action_identity;
    std::optional<OepEvaluationCache> scores;
    if (reclaim || trial.value_or(0) > 0) scores.emplace();
    const auto reuse_deep = [&](OepGenome& g) {
        // In propagation modes, share feedback only between exact genotypes.
        if (!scores || !scores->restore(evaluation_key(ctx, g, reply_identity), g)) return false;
        if (diagnostics) ++diagnostics->reused_horizons;
        return true;
    };
    const int k_el = std::clamp(config.ply2_elite_count, 1, 6);
    const int mid = std::clamp(config.ply2_mid_elite_count, 0, pop_size);
    const int bound = 1 + mid + std::min(8, k_el + (n_units <= 3 ? 3 : 0));
    using Reviews = search::DeferredReviews<OepEvaluationKey, OepGenome, OepEvaluationCache::max_deep>;
    std::optional<Reviews> reviews;
    if (reclaim && !flex_disabled) reviews.emplace(bound);

    const auto better = [](const OepGenome& a, const OepGenome& b) {
        return OepParent{&a, a.rank_key} < OepParent{&b, b.rank_key};
    };
    const auto review_key = [&](const OepGenome& g) { return evaluation_key(ctx, g, OepIdentity::reply); };
    const auto request_review = [&](const OepGenome& g, bool ordinary) {
        if (reviews) reviews->request(evaluation_key(ctx, g, OepIdentity::genome), review_key(g), ordinary);
    };
    bool collecting = reviews.has_value();
    const auto screened = [&](const OepGenome& g) {
        if (collecting) reviews->consider(review_key(g), g, better);
    };
    unsigned saved_first = 0;
    auto eval_ply1 = [&](OepGenome& g) {
        OepEvaluationCache::Entry* slot = nullptr;
        OepEvaluationKey key{};
        if (scores) {
            if (propagate && reuse_deep(g)) return;
            key = evaluation_key(ctx, g, action_identity);
            if (merge_followups) {
                const auto orders = evaluation_key(ctx, g, OepIdentity::active_orders);
                slot = &scores->shallow_slot(key, &orders);
            } else {
                slot = &scores->shallow_slot(key);
            }
            if (slot->result.ply1_score != std::numeric_limits<int>::min() && slot->key == key) {
                OepEvaluationCache::copy_scores(g, slot->result);
                screened(g);
                ++saved_first;
                if (diagnostics) ++diagnostics->reused_ply1;
                return;
            }
        }
        const auto m = simulate_ply1_genome(ctx, g, scratch_s1);
        g.ply1_score = m.score;
        g.ply2_delta = 0;
        g.ply3_gain = 0;
        g.total_score = m.score;
        g.rank_key = m.score;
        if (ctx.root_potential.weight_sum)
            rank_wavefront_leaf(ctx.root_potential, g, leaf_endpoints(ctx.root_potential, scratch_s1, 1));
        g.has_ply2 = false;
        g.has_ply3 = false;
        if (slot) *slot = {key, g};
        screened(g);
        if (diagnostics) ++diagnostics->total_ply1_evals;
    };

    // Seeded doctrinal initial population (pop[0..5] doctrinal, pop[6..P-1] diverse).
    pop[0] = make_baseline_greedy_genome(ctx);
    eval_ply1(pop[0]);
    // Only one decision owns this state. The action table, rules and
    // observer remain fixed through all original comparison requests.
    OepContinuation previous;
    auto* const response_cache = reclaim ? &previous : nullptr;
    // Evaluate baseline with flexible horizon too so baseline_score is on the exact same scale!
    if (!flex_disabled) {
        request_review(pop[0], true);
        evaluate_flexible_horizon(ctx, pop[0], scratch_s1, true, diagnostics, response_cache);
        if (scores) scores->remember(evaluation_key(ctx, pop[0], reply_identity), pop[0]);
    }
    const int baseline_total_score = pop[0].total_score;
    // Retain a copy independently of the breeding population. A later
    // shallow score can displace a plan already evaluated against a reply.
    OepGenome earlier = pop[0];
    if (diagnostics) diagnostics->baseline_score = baseline_total_score;

    for (int i = 1; i < pop_size; ++i) {
        if (complete_population) {
            // The greedy action already occupies slot zero.
            auto& g = pop[static_cast<std::size_t>(i)];
            g.action_idx[0] = static_cast<std::int8_t>(i <= pop[0].action_idx[0] ? i - 1 : i);
            g.signature = compute_genome_signature(g, n_units);
        } else if (i <= 5) {
            pop[static_cast<std::size_t>(i)] = make_doctrinal_genome(ctx, i, rng);
        } else if (i == 6) {
            // Explicit wait-all / defensive hold genome (ensures safe waiting is always in the pool for Paper #5!).
            OepGenome hold{};
            for (int u = 0; u < n_units; ++u) {
                hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                hold.action_idx[static_cast<std::size_t>(u)] = 0;
                hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
            }
            hold.signature = compute_genome_signature(hold, n_units);
            pop[static_cast<std::size_t>(i)] = hold;
        } else if (i == 7) {
            // Artillery/Navy-only fire + everyone else waits/screens (explicit 2-turn breach+hold seed for Paper #5!).
            OepGenome siege_hold{};
            for (int u = 0; u < n_units; ++u) {
                siege_hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                if (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) {
                    int best_ranged = 0;
                    int best_sc = -10;
                    const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                    for (int a = 1; a < cnt; ++a) {
                        const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                        if ((ac.kind == OepActionKind::attack_only || ac.kind == OepActionKind::move_attack) &&
                            ac.prior_score > best_sc) {
                            best_sc = ac.prior_score;
                            best_ranged = a;
                        }
                    }
                    siege_hold.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(best_ranged);
                } else {
                    siege_hold.action_idx[static_cast<std::size_t>(u)] = 0; // Hold / screen!
                }
                siege_hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
            }
            siege_hold.signature = compute_genome_signature(siege_hold, n_units);
            pop[static_cast<std::size_t>(i)] = siege_hold;
        } else {
            // Diverse permuted & action-sampled genomes.
            OepGenome rnd{};
            for (int u = 0; u < n_units; ++u) rnd.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
            for (int u = n_units - 1; u > 0; --u) {
                std::swap(rnd.order[static_cast<std::size_t>(u)],
                          rnd.order[static_cast<std::size_t>(rng.next_int(u + 1))]);
            }
            for (int u = 0; u < n_units; ++u) {
                const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                rnd.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(cnt));
                const int bcnt = ctx.blitz_counts[static_cast<std::size_t>(u)];
                rnd.blitz_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(bcnt));
            }
            repair_genome_choreography(ctx, rnd, rng);
            rnd.signature = compute_genome_signature(rnd, n_units);
            pop[static_cast<std::size_t>(i)] = rnd;
        }
    }
    const int seed_slot = ctx.surge.entry_action < 0 ? -1 :
        place_surge_seed(ctx, std::span(pop).first(static_cast<std::size_t>(pop_size)));
    if (seed_slot >= 0) {
        if (diagnostics) ++diagnostics->surge_seeds;
        note_operator(country, "u_seed");
    }
    for (int i = 1; i < pop_size; ++i) eval_ply1(pop[static_cast<std::size_t>(i)]);
    if (seed_slot >= 0 && definitions.ai_ablation.operator_trial.select_fixture_seed(country))
        selected_fixture_seed = pop[static_cast<std::size_t>(seed_slot)];

    const auto evaluate_reply = [&](OepGenome& g, OepIdentity identity) {
        (void)simulate_ply1_genome(ctx, g, scratch_s1);
        if (diagnostics) ++diagnostics->ply1_replays;
        evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics, response_cache);
        if (scores) scores->remember(evaluation_key(ctx, g, identity), g);
    };
    bool shared_blocked_reply = false;
    auto deepen = [&](OepGenome& g) {
        if (g.has_ply2 || g.has_ply3 || reuse_deep(g)) return;
        if (reclaim && scores->restore_blocked_reply(ctx, g)) {
            // Keep the requested order in the parent and admission records.
            // Its genes can still lead to a successful exchange after crossover.
            scores->remember(evaluation_key(ctx, g, reply_identity), g);
            shared_blocked_reply = true;
            if (diagnostics) ++diagnostics->reused_horizons;
            return;
        }
        evaluate_reply(g, reply_identity);
    };
    // Deferred alternatives compete only after all finalists have been scored.
    std::optional<decltype(pop)> deferred;
    int original_calls = 1; // greedy baseline
    int saved_mid = 0;
    int merged_followups_mid = 0;
    const auto needs_reply = [](const OepGenome& g) { return !g.has_ply2 && !g.has_ply3; };
    auto eval_unique_elites_flex = [&](int k_limit) {
        if (flex_disabled || k_limit <= 0) return;
        std::array<const OepGenome*, 24> evaluated{};
        int eval_cnt = 0;
        for (int i = 0; i < pop_size && eval_cnt < k_limit; ++i) {
            auto& g = pop[static_cast<std::size_t>(i)];
            bool dup = false;
            for (int s = 0; s < eval_cnt; ++s) {
                if (evaluated[static_cast<std::size_t>(s)]->signature == g.signature) { dup = true; break; }
            }
            if (dup) continue;
            evaluated[static_cast<std::size_t>(eval_cnt++)] = &g;
            if (needs_reply(g)) {
                ++original_calls;
                request_review(g, true);
            }
            deepen(g);
            if (better(g, earlier)) earlier = g;
        }
        if (reclaim) {
            saved_mid = original_calls - scores->count;
            if (saved_mid > 0) deferred = pop;
            if (merge_followups && saved_mid > 0) {
                // Separate savings from idle order (already budgeted) from
                // distinct requests that differ only by an unused follow-up.
                std::array<OepEvaluationKey, 25> actions{};
                actions[0] = evaluation_key(ctx, scores->deep[0].result, OepIdentity::active_orders);
                int count = 1;
                for (int i = 0; i < eval_cnt; ++i) {
                    const auto key = evaluation_key(ctx, *evaluated[i], OepIdentity::active_orders);
                    if (std::find(actions.begin(), actions.begin() + count, key) == actions.begin() + count)
                        actions[count++] = key;
                }
                merged_followups_mid = count - scores->count;
            }
        }
        if (propagate) {
            for (int i = 0; i < pop_size; ++i) {
                auto& g = pop[static_cast<std::size_t>(i)];
                if (!g.has_ply2 && !g.has_ply3) reuse_deep(g);
            }
        }
    };

    const bool coord_oep_relief_on = definitions.ai_ablation.operator_trial.coord_oep_relief(country);
    std::optional<OepGenome> budget_relief_cand;
    auto build_relief_variant = [&](const OepGenome& base_g) -> std::optional<OepGenome> {
        int best_ru = -1, best_ra = -1, best_rscore = -1;
        for (int u = 0; u < n_units; ++u) {
            const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
            const int cur_a = std::clamp<int>(base_g.action_idx[static_cast<std::size_t>(u)], 0, std::max(0, cnt - 1));
            const bool busy_hostile_cap =
                ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(cur_a)].is_objective_capture;
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (!ac.is_city_relief || ac.landing_idx < 0) continue;
                const int rscore =
                    static_cast<int>(ctx.initial_state.tiles[static_cast<std::size_t>(ac.landing_idx)].city_value) * 2 +
                    (busy_hostile_cap ? 0 : 1);
                if (rscore > best_rscore) {
                    best_rscore = rscore;
                    best_ru = u;
                    best_ra = a;
                }
            }
        }
        if (best_ru < 0) return std::nullopt;
        OepGenome rel = base_g;
        rel.action_idx[static_cast<std::size_t>(best_ru)] = static_cast<std::int8_t>(best_ra);
        rel.blitz_idx[static_cast<std::size_t>(best_ru)] = 0;
        rel.signature = compute_genome_signature(rel, n_units);
        return rel;
    };

    const search::EvolutionSchedule schedule{
        pop_size, gens, elites, parent_pool, flex_disabled ? -1 : config.ply2_mid_gen, complete_population};
    const auto review = [&] { eval_unique_elites_flex(config.ply2_mid_elite_count); };
    const auto rank = [&](std::span<const OepGenome> current, std::span<OepParent> parents, int copied, int pool) {
        rank_oep_parents(ctx, current, reclaim && scores->count ? &*scores : nullptr,
                         reply_identity, parents, copied, pool);
    };
    const auto breed = [&](const OepGenome& leader, bool last, const auto& select) {
        // The opt-in relief variant uses the final offspring slot with no extra
        // evaluation and no parent draws. Otherwise breed the ordinary child.
        if (last && coord_oep_relief_on && n_units >= 4) {
            if (auto rel = build_relief_variant(leader)) {
                eval_ply1(*rel);
                budget_relief_cand = *rel;
                return *rel;
            }
        }
        const auto& pa = select();
        const auto& pb = select();
        OepGenome child = crossover_and_mutate(ctx, pa, pb, rng);
        eval_ply1(child);
        return child;
    };
    search::evolve<OepParent>(pop, schedule, rng, better, review, rank, breed);
    collecting = false; // later guard-only screens do not enter the ordinary stream

    // -------------------------------------------------------------------------
    // Paper #5 Final Flexible Horizon Re-Ranking on Top K_elite Unique Elites
    // (PLUS explicit safe-hold & siege-hold & preservation candidates so Ply-2
    // traps can never be pruned out by myopic Ply-1 greediness!)
    // -------------------------------------------------------------------------
    if (!flex_disabled) {
        // First rank by Ply-1 to collect top K_elite unique elites for Ply-2/Ply-3 evaluation.
        std::array<OepGenome, 8> finalists{};
        int fin_count = 0;
        auto push_finalist = [&](const OepGenome& cand) {
            if (fin_count >= 8) return;
            for (int i = 0; i < fin_count; ++i) {
                if (finalists[static_cast<std::size_t>(i)].signature == cand.signature) return;
            }
            if (complete_population && cand.ply1_score == std::numeric_limits<int>::min()) {
                // Hold, preservation and siege can refer to an already scored action.
                for (int i = 0; i < pop_size; ++i) {
                    if (pop[i].action_idx[0] == cand.action_idx[0]) {
                        finalists[fin_count++] = pop[i];
                        return;
                    }
                }
            }
            finalists[static_cast<std::size_t>(fin_count++)] = cand;
        };

        for (int i = 0; i < pop_size && fin_count < k_el; ++i) {
            push_finalist(pop[static_cast<std::size_t>(i)]);
        }

        // Strict zero-extra-eval finalist substitution: only replace the final slot if it has not yet
        // consumed a Ply-2 evaluation, keeping total Ply-1 and Ply-2 evaluations <= baseline budget.
        if (budget_relief_cand && fin_count == k_el &&
            !finalists[static_cast<std::size_t>(k_el - 1)].has_ply2 &&
            !finalists[static_cast<std::size_t>(k_el - 1)].has_ply3) {
            bool dup = false;
            for (int i = 0; i < fin_count; ++i) {
                if (finalists[static_cast<std::size_t>(i)].signature == budget_relief_cand->signature) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                finalists[static_cast<std::size_t>(k_el - 1)] = *budget_relief_cand;
            }
        }

        const int ordinary_finalists = fin_count;
        // For small/tactical clusters (<= 3 units), also guarantee preservation/hold/siege-hold get a
        // Ply-2 + Ply-3 check so myopic Ply-1 traps can never prune out safe defensive holds!
        if (n_units <= 3) {
            SplitMix64 eval_rng{seed ^ UINT64_C(0x517cc1b727220a95)};
            push_finalist(make_doctrinal_genome(ctx, 3, eval_rng));
            {
                OepGenome hold{};
                for (int u = 0; u < n_units; ++u) {
                    hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                    hold.action_idx[static_cast<std::size_t>(u)] = 0;
                    hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
                }
                hold.signature = compute_genome_signature(hold, n_units);
                push_finalist(hold);
            }
            {
                OepGenome siege_hold{};
                for (int u = 0; u < n_units; ++u) {
                    siege_hold.order[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(u);
                    const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                    if (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) {
                        int best_ranged = 0;
                        int best_sc = -10;
                        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                        for (int a = 1; a < cnt; ++a) {
                            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                            if ((ac.kind == OepActionKind::attack_only || ac.kind == OepActionKind::move_attack) &&
                                ac.prior_score > best_sc) {
                                best_sc = ac.prior_score;
                                best_ranged = a;
                            }
                        }
                        siege_hold.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(best_ranged);
                    } else {
                        siege_hold.action_idx[static_cast<std::size_t>(u)] = 0;
                    }
                    siege_hold.blitz_idx[static_cast<std::size_t>(u)] = 0;
                }
                siege_hold.signature = compute_genome_signature(siege_hold, n_units);
                push_finalist(siege_hold);
            }
        }

        if (deferred)
            original_calls += static_cast<int>(std::count_if(finalists.begin(), finalists.begin() + fin_count,
                                                             needs_reply));
        // Capture the actual unpaid obligations before equivalent slots
        // are refilled. A carried result cannot donate a second payment.
        for (int i = 0; i < fin_count; ++i)
            if (needs_reply(finalists[i])) request_review(finalists[i], i < ordinary_finalists);
        if (diverse_final) {
            // Preserve all original admissions (including relief and small-group
            // safeguards) before filling redundant ordinary slots. Equal actions
            // have equal deep scores, so keep the original lowest-signature tie.
            const auto filled = refill_oep_finalists(ctx, finalists, fin_count, ordinary_finalists,
                                                       std::span<const OepGenome>(pop.data(), pop_size), action_identity);
            fin_count = filled.kept;
            if (reviews) {
                for (int i = fin_count - filled.added; i < fin_count; ++i)
                    if (needs_reply(finalists[i])) reviews->refill(review_key(finalists[i]));
            }
            // A choice merged here may be the same pair paid for at mid-round.
            // Reserve the new savings for final admissions before any leftovers.
            saved_mid -= std::min(merged_followups_mid, filled.added);
        }
        for (int i = 0; i < fin_count; ++i) {
            auto& fg = finalists[static_cast<std::size_t>(i)];
            if (fg.ply1_score == std::numeric_limits<int>::min()) {
                eval_ply1(fg);
            }
            deepen(fg);
        }
        if (deferred) {
            // A duplicate carried out of the middle round may also occupy
            // two final slots. Never spend the same saved reply twice.
            const int limit = std::min(original_calls, scores->count + saved_mid);
            for (int i = 0; i < pop_size && scores->count < limit; ++i) {
                auto& extra = (*deferred)[i];
                const int used = scores->count;
                if (reviews && needs_reply(extra)) reviews->refill(review_key(extra));
                deepen(extra);
                if (scores->count > used && extra.rank_key > earlier.rank_key) earlier = extra;
            }
        }
        if (shared_blocked_reply) {
            const int limit = scores->count;
            scores->fold_blocked_replies(ctx);
            // All original requests have had their turn. Only a distinct,
            // strictly better alternative can change the outcome.
            for (int i = 0; i < pop_size && scores->count < limit; ++i) {
                // Checking availability is not a request for a cached score.
                if (!needs_reply(pop[i]) || scores->lookup(evaluation_key(ctx, pop[i], OepIdentity::reply))) continue;
                auto extra = pop[i];
                if (reviews) reviews->refill(review_key(extra));
                evaluate_reply(extra, OepIdentity::reply);
                if (extra.rank_key > earlier.rank_key) earlier = extra;
            }
        }
        // Only the winner is consumed. Avoid sorting the rest of the fixed buffer.
        if (fin_count > 0)
            pop[0] = *std::min_element(finalists.begin(), finalists.begin() + fin_count, better);
        if (diagnostics) {
            diagnostics->earlier_rank = earlier.rank_key;
            diagnostics->finalist_rank = pop[0].rank_key;
        }
        // Only compare after both sides have used the same horizon policy.
        // Keep the original finalist on ties, without taking a search slot.
        if (ctx.theater_rollout && earlier.rank_key > pop[0].rank_key) pop[0] = earlier;
        // Finish earlier comparisons first, including separate savings on
        // equal post-action states. A modified menu invalidates old keys.
        if (reviews && !selected_fixture_seed &&
            !review_vacant_moves(ctx, vis, saved_first, previous.complete_reuses(), pop[0], scratch_s1, diagnostics)) {
            for (int i = 0; i < scores->count; ++i) {
                const auto& g = scores->deep[i].result;
                reviews->paid(review_key(g), g.has_ply2 && g.has_ply3);
            }
            const auto check = [&](OepGenome& g) -> std::optional<std::int64_t> {
                (void)simulate_ply1_genome(ctx, g, scratch_s1);
                if (diagnostics) {
                    ++diagnostics->ply1_replays;
                    ++diagnostics->deferred_evals;
                }
                evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);
                note_operator(country, "oep_deferred_checked");
                return g.rank_key;
            };
            if (auto extra = reviews->finish(pop[0].rank_key, check)) {
                pop[0] = *extra;
                note_operator(country, "oep_deferred_selected");
            }
        }
    }

    const OepGenome& best = selected_fixture_seed ? *selected_fixture_seed : pop[0];
    const auto& surge = ctx.surge;
    if (surge.entry_action >= 0 && surge.reserve >= 0 && surge.reserve < n_units &&
        best.action_idx[surge.reserve] == surge.entry_action) {
        note_operator(country, retains_surge_sequence(ctx, best) ? "u_seed_selected" : "u_entry_without_sequence");
    }
    if (diagnostics) {
        diagnostics->best_ply1_score = best.ply1_score;
        diagnostics->best_ply2_delta = best.ply2_delta;
        diagnostics->best_ply3_gain = best.ply3_gain;
        diagnostics->best_total_score = best.total_score;
        diagnostics->selected_rank = best.rank_key;
        diagnostics->wavefront_builds = ctx.root_potential.weight_sum > 0 ? 1 : 0;
        diagnostics->potential_numerator = best.potential_delta;
    }

    if (ctx.root_potential.weight_sum) {
        note_operator(country, "g_field");
        note_operator(country, "g_numerator", best.potential_delta);
    }
    const auto observe_portfolio = [&](int slot) {
        if (!decision_observer) return;
        const auto world = [&](int index) { return index < 0 ? -1 : ctx.initial_state.tiles[index].world_tile; };
        for (int i = 0; i < ctx.action_counts[slot]; ++i) {
            const auto& candidate = ctx.actions[slot][i];
            decision_observer->oep_candidate(world(candidate.landing_idx), world(candidate.target_idx),
                                             candidate.kind == OepActionKind::wait, candidate.requires_vacant_landing);
        }
    };

    // Count non-wait actions in winning genome.
    int non_wait_actions = 0;
    for (int step = 0; step < n_units; ++step) {
        const std::int8_t u_slot = best.order[static_cast<std::size_t>(step)];
        const auto& act = ctx.actions[static_cast<std::size_t>(u_slot)]
                                     [static_cast<std::size_t>(best.action_idx[static_cast<std::size_t>(u_slot)])];
        if (act.kind != OepActionKind::wait) ++non_wait_actions;
    }
    if (diagnostics) diagnostics->chosen_action_count = non_wait_actions;

    // Extract the FIRST immediately executable non-wait action in `best.order`.
    // (Skipping `wait` entries lets active openers execute first without changing board state!)
    for (int step = 0; step < n_units; ++step) {
        const std::int8_t u_slot = best.order[static_cast<std::size_t>(step)];
        const auto& act = ctx.actions[static_cast<std::size_t>(u_slot)]
                                     [static_cast<std::size_t>(best.action_idx[static_cast<std::size_t>(u_slot)])];
        if (act.kind == OepActionKind::wait) continue;
        if (auto plan = action_to_live_plan(ctx, position, definitions, country, vis, u_slot, act)) {
            observe_portfolio(u_slot);
            emit_oep_telemetry("oep_accepted", &ctx, &best, baseline_total_score, non_wait_actions, plan->source);
            if (diagnostics) diagnostics->chosen_lead_tile = plan->source;
            return plan;
        }
    }

    // All cluster units chose `wait`:
    // If there are active enemies or contested hostile cities in the cluster, explicitly return WAIT
    // for `lead_request.source` so we preserve Paper #5 safe holding (and don't fall back into a
    // myopic Ply-1 suicidal capture or premature Turn-1 storm!).
    // Otherwise (no enemies & no hostile cities, e.g. rear unit under A3N-disabled ablation),
    // return nullopt so strategic movement marches the unit toward the front.
    bool has_contested_site = false;
    for (int i = 0; i < ctx.initial_state.tile_count; ++i) {
        const auto& t = ctx.initial_state.tiles[static_cast<std::size_t>(i)];
        if (t.city_value > 0 && t.owner_side == 2) {
            has_contested_site = true;
            break;
        }
    }
    if (ctx.initial_state.enemy_count > 0 || has_contested_site) {
        if (ctx.friendly_can_wait[0]) {
            observe_portfolio(0);
            emit_oep_telemetry("oep_explicit_wait", &ctx, &best, baseline_total_score, non_wait_actions, lead_request.source);
            if (diagnostics) diagnostics->chosen_lead_tile = lead_request.source;
            return AiPlan{-1, lead_request.source, lead_request.source, -1, AiPlanKind::move_or_wait};
        }
    }
    emit_oep_telemetry("oep_wait_fallback", &ctx, &best, baseline_total_score, non_wait_actions, -1);
    return std::nullopt;
}

} // namespace ew4::rules
