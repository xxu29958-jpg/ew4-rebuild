#pragma once

#include "panel_search.hpp"
#include "paired_replies.hpp"
#include "risk.hpp"
#include <array>
#include <cstddef>
#include <optional>

namespace ew4::search {
struct IsNode {
    int key = -1;
    int first_child = -1;
    int sibling = -1;
    int availability = 0;
    int visits = 0;
    std::int64_t sum = 0;
    int first_sample = -1;
};

struct ReturnSample {
    int value;
    int next;
};

inline void backpropagate(IsNode &node, int value, std::vector<ReturnSample> &samples) {
    ++node.visits;
    node.sum += value;
    int *link = &node.first_sample;
    while (*link >= 0 && samples[*link].value < value)
        link = &samples[*link].next;
    const int successor = *link;
    *link = static_cast<int>(samples.size());
    samples.push_back({value, successor});
}

inline int lower_quartile(const IsNode &node, const std::vector<ReturnSample> &samples) {
    int index = node.first_sample;
    return lower_tail_quarter(node.visits, [&]() {
        const auto& sample = samples[index];
        index = sample.next;
        return sample.value;
    });
}

// All compatible existing children get one availability event, including when expanding a sibling.
template <typename Key>
std::pair<int, int> select_child(std::vector<IsNode> &arena, int parent, int count, Key key, bool maximize) {
    int first_new = -1, choice = -1, selected_node = -1;
    std::pair<int, int> pending{-1, -1};
    double best = -std::numeric_limits<double>::infinity();
    for (int i = 0; i < count; ++i) {
        const int action = key(i);
        int child = arena[parent].first_child;
        while (child >= 0 && arena[child].key != action)
            child = arena[child].sibling;
        if (child < 0) {
            if (first_new < 0) first_new = i;
            continue;
        }
        auto &node = arena[child];
        ++node.availability;
        // A previous attempt may have exhausted its slice before observing
        // any reply. Try fresh siblings first. Never divide by zero visits.
        if (node.visits == 0) {
            if (pending.first < 0) pending = {i, child};
            continue;
        }
        const double exploitation = static_cast<double>(maximize ? node.sum : -node.sum) / node.visits;
        const double ucb = exploitation + 45.0 * std::sqrt(std::log(node.availability) / node.visits);
        if (ucb > best) {
            best = ucb;
            choice = i;
            selected_node = child;
        }
    }
    if (first_new >= 0) {
        const int idx = static_cast<int>(arena.size());
        arena.push_back({key(first_new), -1, arena[parent].first_child, 1});
        arena[parent].first_child = idx;
        return {first_new, idx};
    }
    if (pending.first >= 0) return pending;
    return {choice, selected_node};
}

// The first deep pass already uses this per-root estimate to decide
// whether a fourth ply fits. Allow one initial screen per ordinary root.
// Size this decision before optional probes, so a probe cannot change the
// allocator that evaluates its competitors.
inline constexpr int deep_visit_estimate = 12;
inline void schedule_crowded_pool(Limits& config, int ordinary_width) {
    if (!config.use_tree || config.single_ply || config.staged || config.min_canonical_root_visits > 0 ||
        ordinary_width < 2 || config.max_node_budget < 64) return;
    if (ordinary_width > std::min(2048, config.max_node_budget) / (1 + deep_visit_estimate)) {
        config.staged = true;
        if (!config.screen_mode) config.screen_mode = 1;
    }
}

// The caller classifies legal roots before the first transition. Only
// ordinary, including genuinely widened, proposals determine the allocator.
// Unmarked external proposals may compete but cannot select the scheduler.
enum class Role { excluded, ordinary, optional, external };

template<class Candidates, class Classify>
void schedule_portfolio(Limits& config, const Candidates& candidates, Classify classify) {
    config.stable_roots = config.use_tree;
    config.probe_index = -1;
    config.further_probes.clear();
    int width = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto role = classify(i, candidates[i]);
        if (role == Role::ordinary) ++width;
        if (role == Role::optional) {
            if (config.probe_index < 0) config.probe_index = static_cast<int>(i);
            else config.further_probes.push_back(static_cast<int>(i));
        }
    }
    schedule_crowded_pool(config, width);
    const bool fixed_screen = config.staged && config.screen_mode == 1 && !config.diverse;
    const bool automatic_tree = !config.staged && config.use_tree && !config.single_ply &&
                                config.min_canonical_root_visits == 0 && config.max_node_budget >= 64;
    if (!fixed_screen && !automatic_tree) {
        config.probe_index = -1;
        config.further_probes.clear();
    }
}

// A paid reply may still have unexamined follow-ups. An older adapter
// without a completion signal cannot certify an exact fit at the cap.
template<class Model, class Reply>
auto counter_options(Model& model, Reply& reply, int limit, int& cursor, bool* cut) {
    if constexpr (requires { model.counters(reply, limit, cursor, cut); }) {
        return model.counters(reply, limit, cursor, cut);
    } else {
        auto options = model.counters(reply, limit, cursor);
        if (cut && cursor >= limit) *cut = true;
        return options;
    }
}

// Model supplies legal roots, ordered samples, transitions, and evaluations.
// A transition receives the absolute cap and updates the shared node cursor.
// Only this scheduler selects children and the final root. No commit hook.
template<class Model, class Report>
void run(Model& model, const Limits& config, std::size_t canonical_count, Report& trace) {
    trace.adjudicated = {};
    trace.chosen_candidate_id = -1;
    if constexpr (requires { trace.screen_path; }) trace.screen_path = {};
    if (trace.nodes_evaluated >= std::min(2048, config.max_node_budget)) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
        return;
    }
    auto &candidates = trace.candidates;
    const bool single_ply = config.single_ply;
    const bool search = config.use_tree;
    const bool use_staged = config.staged;
    if (use_staged) {
        std::vector<int> feasible_legal;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (model.legal(candidates[i])) feasible_legal.push_back(static_cast<int>(i));
        }
        if (feasible_legal.empty()) return;
        if (feasible_legal.size() > 1) {
            halving(model, config, feasible_legal, trace);
            return;
        }
    }

    std::vector<int> legal;
    std::vector<typename Model::Screen> screens(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (model.legal(candidates[i])) legal.push_back(static_cast<int>(i));
    }
    // Preserve the progressive widening boundary, including rejected rows
    // inside the prefix. Only eligible roots participate in either block.
    std::vector<typename Model::Key> keys;
    if (config.stable_roots && legal.size() > 1) {
        keys.resize(candidates.size());
        for (int i : legal) keys[i] = model.key(candidates[i]);
        const auto split = std::partition_point(legal.begin(), legal.end(), [&](int i) {
            return static_cast<std::size_t>(i) < canonical_count;
        });
        const auto less = [&](int a, int b) { return keys[a] < keys[b]; };
        std::sort(legal.begin(), split, less);
        std::sort(split, legal.end(), less);
    }
    const auto available = std::min(2048, config.max_node_budget) - trace.nodes_evaluated;
    if (static_cast<int>(legal.size()) > available) legal.resize(static_cast<std::size_t>(available));
    for (int i : legal) {
        auto& c = candidates[i];
        screens[i] = model.screen(c);
        ++c.nodes_evaluated;
        ++trace.nodes_evaluated;
        record_event(trace, Trial{Phase::screen, i, 0, trace.nodes_evaluated - 1, trace.nodes_evaluated,
                                  std::min(2048, config.max_node_budget), 0, c.base_score, true});
    }
    if (legal.empty()) return;
    trace.max_search_depth = 1;
    if (legal.size() == 1 || single_ply || !search) {
        trace.adjudication_mode = "single_or_non_ismcts";
        trace.screen_nodes_spent = trace.nodes_evaluated;
        if (!single_ply && legal.size() > 1) {
            for (std::size_t j = 0; j < legal.size(); ++j) {
                auto branch = config;
                branch.max_node_budget = trace.nodes_evaluated + (config.max_node_budget - trace.nodes_evaluated) /
                                                                     static_cast<int>(legal.size() - j);
                const int i = legal[j], before = trace.nodes_evaluated;
                model.deepen(branch.max_node_budget, trace.nodes_evaluated, screens[i], candidates[i]);
                candidates[i].nodes_evaluated += trace.nodes_evaluated - before;
                trace.contender_nodes_spent += trace.nodes_evaluated - before;
                record_event(trace, Trial{Phase::branch, i, 0, before, trace.nodes_evaluated,
                                          branch.max_node_budget, 1, candidates[i].total_score, true});
                candidates[i].root_visits = 1;
                candidates[i].belief_draws = 1;
                candidates[i].effective_visits = 1;
                candidates[i].search_horizon = 3;
                candidates[i].risk_support = 1;
                candidates[i].panel_reply_cap = config.max_adversary_responses;
                candidates[i].allocator_stage_reached = 2;
            }
        } else {
            for (int i : legal) {
                candidates[i].belief_draws = 1;
                candidates[i].effective_visits = 1;
                candidates[i].search_horizon = 1;
                candidates[i].risk_support = 1;
                candidates[i].allocator_stage_reached = 1;
                model.finish_screen(candidates[i], screens[i]);
            }
        }
    } else {
        trace.adjudication_mode = "ismcts_ucb";
        trace.screen_nodes_spent = trace.nodes_evaluated;
        const auto observed = model.observed();
        std::vector<IsNode> arena;
        const int budget = std::min(2048, config.max_node_budget);
        arena.reserve(static_cast<std::size_t>(budget) + 1);
        arena.emplace_back();
        std::vector<ReturnSample> samples;
        samples.reserve(static_cast<std::size_t>(2 * budget));
        std::vector<int> roots(candidates.size(), -1);
        std::vector<std::optional<int>> worst_binding(candidates.size());
        std::vector<typename Model::Binding> actors(candidates.size());
        std::vector<int> cand_replies(candidates.size(), 0);
        std::vector<int> cand_max_ply(candidates.size(), 1);
        const int canonical = static_cast<int>(
            std::count_if(legal.begin(), legal.end(), [&](int i) { return static_cast<std::size_t>(i) < canonical_count; }));
        const int min_canon_visits = config.min_canonical_root_visits;
        auto transitions = config;
        transitions.max_node_budget = budget;
        int iterations = 0;
        // A panel certificate alone cannot close a tree: even a fixed
        // world can expose new responses under UCB. Require an explicit
        // adapter proof, two consistent complete terminal visits per
        // legal root (including widening), and no visit-count obligation.
        [[maybe_unused]] int unconfirmed = config.reject_unresolved && !min_canon_visits
                            ? static_cast<int>(legal.size()) : 0;
        // Optional prefix entries share the real clock. Every other root
        // uses one ordinary stream. UCB availability and widening are real
        // opportunities even when an optional entry wins this iteration.
        const auto optional_prefix = [&](int i) {
            return static_cast<std::size_t>(i) < canonical_count && config.optional_root(i);
        };
        const int extras = config.probe_index < 0 ? 0 :
            static_cast<int>(std::count_if(legal.begin(), legal.end(), optional_prefix));
        const bool paired = extras > 0 && canonical > extras;
        int ordinary_draw = 0;
        int deferred = 0; // reserved slices must see the original logical cursor
        bool additional = false;
        // A later, independent recovery never advances the old allocator's
        // clock. The old allocator itself can already release paid leaves.
        int held = 0;
        const bool exact = (config.share_tree_steps || config.last_tree_opening) &&
                           config.reject_unresolved && resolves_at_limit(model);
        const bool shared = paired && config.share_tree_steps && exact && tree_payments_only(model);
        PairedReplies<Model> pairs;
        bool fresh_suffix = false, last_opening = false;
        constexpr int minimum_visit = 3;
        const auto width_at = [&](int step) {
            return std::min(static_cast<int>(legal.size()),
                            std::max(1, canonical) + static_cast<int>(std::sqrt(step) / 2));
        };
        while (trace.nodes_evaluated < budget && iterations < 512) {
            int remaining_canon_visits = 0;
            if (min_canon_visits > 0) {
                for (int i : legal) {
                    if (static_cast<std::size_t>(i) >= canonical_count) continue;
                    const int v = roots[i] >= 0 ? arena[roots[i]].visits : 0;
                    if (v < min_canon_visits) remaining_canon_visits += (min_canon_visits - v);
                }
            }
            const bool in_min_visit_pass = remaining_canon_visits > 0;
            const int limit = budget - held - deferred;
            const int rem_budget = limit - trace.nodes_evaluated;
            if (in_min_visit_pass) {
                const int per_visit_cap = std::max(minimum_visit, rem_budget / remaining_canon_visits);
                transitions.max_node_budget = std::min(limit, trace.nodes_evaluated + per_visit_cap);
            } else {
                transitions.max_node_budget = limit;
            }
            const bool allow_ply4 = !in_min_visit_pass || (rem_budget >= remaining_canon_visits * deep_visit_estimate);

            if constexpr (requires(const Model& m) { m.minimum_visit_cost(observed, allow_ply4); }) {
                // Only a previously unaffordable visit. The bound covers
                // every eligible root, draw and recoverable continuation.
                const bool deep = allow_ply4 && budget >= 64;
                if (fresh_suffix && std::as_const(model).minimum_visit_cost(observed, deep) >
                                        budget - trace.nodes_evaluated) break;
            }
            const int width = width_at(iterations);
            if (paired && !in_min_visit_pass) {
                // Also budget for entries that will be open by the last
                // step of this sweep or at the next iteration, whichever
                // is later. Only the current width determines eligibility.
                // Reuse the existing minimum slice for pending entries,
                // without assigning visits to any particular proposal.
                const int due = width_at(std::max(iterations + 1, canonical - 1));
                int pending = 0;
                for (int k = 0; k < width; ++k) pending += roots[legal[k]] < 0;
                pending = std::max(1, pending) + (due - width);
                if (pending >= 2 && rem_budget / pending >= 2) {
                    const int reserve = std::min(minimum_visit, rem_budget / pending);
                    transitions.max_node_budget = limit - (pending - 1) * reserve;
                }
            }
            // Until the last unrestricted slice, a saved leaf cannot expand
            // this visit or change any later proposal's original allowance.
            const bool reserve = in_min_visit_pass || transitions.max_node_budget < limit;
            // Only a strict global visit may spend new savings in place.
            // Its first extra charge would have been a terminal rejection.
            // Still reserve them for computing subsequent local quotas.
            const bool hold = reserve || !additional || !exact;
            if (!reserve) transitions.max_node_budget = hold ? budget - held : budget;
            const auto [action, root] = select_child(arena, 0, width, [&](int j) { return legal[j]; }, true);
            const int i = legal[action];
            int draw = iterations;
            if (paired && !optional_prefix(i)) {
                if (roots[i] < 0 && action >= canonical) {
                    // Inverse of floor(sqrt(iterations) / 2). A newly
                    // exposed root cannot use a sample from before it
                    // became eligible. Keep widening on the real clock.
                    const int extension = action - canonical + 1;
                    ordinary_draw = std::max(ordinary_draw, 4 * extension * extension);
                }
                draw = ordinary_draw++;
            }
            auto det = model.draw(observed, draw);
            auto &c = candidates[i];
            roots[i] = root;
            std::array<int, 4> path{root};
            int depth = 1;
            int eval_cursor = trace.nodes_evaluated + 1; // +1 for Ply-1 forward simulation below
            typename Model::Notes notes;
            auto restore = trial_checkpoint(model, c);
            auto path_queries = reply_path<Model>();
            auto [fresh, base] = pairs.play(path_queries, model, det, c, notes, draw);
            const auto& after = pairs.open(model, fresh, draw, ordinary_draw, shared, hold);
            int value = base;
            bool cut = eval_cursor >= transitions.max_node_budget && !last_opening;
            TerminalCost terminal(reserve, additional);
            auto reactions = !cut
                                 ? pairs.responses(path_queries, model, draw, after, base, transitions.max_node_budget,
                                                   eval_cursor, config.reject_unresolved || additional ? &cut : nullptr)
                                 : std::vector<typename Model::Response>{};
            // Preserve the reference policy on existing opportunities. On
            // subsequent visits a prefix is not a new independent return.
            const bool unknown = config.reject_unresolved && config.max_adversary_responses > 0 &&
                                 cut && reactions.empty();
            int pending = additional && cut && config.max_adversary_responses > 0 ? 2 : 0;
            int reply_end = eval_cursor;
            int counter_end = reply_end, counters = 0, follows = 0;
            if (!reactions.empty()) {
                const auto [r, child] = select_child(
                    arena, root, static_cast<int>(reactions.size()),
                    [&](int j) { return model.key(reactions[j]); }, false);
                path[depth++] = child;
                auto &rx = reactions[r];
                bool counter_cut = false;
                auto options = counter_options(model, rx, transitions.max_node_budget, eval_cursor,
                                               additional ? &counter_cut : nullptr);
                if (!pending && counter_cut) pending = 3;
                counter_end = eval_cursor;
                counters = static_cast<int>(options.size());
                std::stable_sort(options.begin(), options.end(), [&](const auto& a, const auto& b) {
                    return model.value(a) > model.value(b);
                });
                const auto [reply, grandchild] = options.empty()
                                                     ? std::pair{0, -1}
                                                     : select_child(
                                                           arena, child, static_cast<int>(options.size()),
                                                            [&](int j) { return model.key(options[j]); }, true);
                if (grandchild >= 0) path[depth++] = grandchild;
                if (grandchild >= 0) {
                    const auto &counter = options[reply];
                    value = std::min(base, model.value(counter));
                    if (allow_ply4 && config.max_node_budget >= 64 && !pending &&
                        (eval_cursor < transitions.max_node_budget || additional)) {
                        bool leaf_cut = false;
                        auto next = terminal_responses(path_queries, model, after, rx, counter,
                                                       transitions.max_node_budget, eval_cursor,
                                                       additional ? &leaf_cut : nullptr, terminal);
                        if (leaf_cut) pending = 4;
                        follows = static_cast<int>(next.size());
                        if (!next.empty()) {
                            const auto [follow, leaf] = select_child(
                                arena, grandchild, static_cast<int>(next.size()),
                                [&](int j) { return model.key(next[j]); }, false);
                            path[depth++] = leaf;
                            value = followup_score(value, model.value(counter), model.value(next[follow]));
                        }
                    }
                    if (!pending && (!worst_binding[i] || value < *worst_binding[i])) {
                        worst_binding[i] = value;
                        model.bind(c, base, rx, counter, draw, actors[i]);
                    }
                    if (!pending) model.note_reply(c, rx, counter);
                } else {
                    value = std::min(base, model.value(rx));
                }
            } else if (!unknown && !pending) {
                model.uncontested(c);
            }
            if (unknown || pending) {
                // Charge the attempt. No sample, annotation or binding.
                restore();
            } else {
                cand_replies[i] += static_cast<int>(reactions.size()) + follows;
                for (int k = 0; k < depth; ++k) {
                    auto &node = arena[path[k]];
                    backpropagate(node, value, samples);
                }
                backpropagate(arena.front(), value, samples);
                cand_max_ply[i] = std::max(cand_max_ply[i], depth);
            }
            const int hits = pairs.close(draw, ordinary_draw, !cut && !pending);
            held += hits;
            if (hold) {
                reply_end -= hits;
                counter_end -= hits;
                eval_cursor -= hits;
                transitions.max_node_budget -= hits;
            }
            deferred += terminal.hits();
            if (reserve) eval_cursor -= terminal.hits();
            const int spent = std::max(1, eval_cursor - trace.nodes_evaluated);
            if (!pending) trace.max_search_depth = std::max(trace.max_search_depth, depth);
            trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
            c.nodes_evaluated += spent;
            const Trial attempt{Phase::tree, i, draw, trace.nodes_evaluated - spent,
                                trace.nodes_evaluated, transitions.max_node_budget, 0, value, !unknown && !pending, -1, terminal.hits(), hits};
            record_event(trace, attempt);
            record_event(trace, TreeVisit{attempt, depth,
                {reply_end - attempt.before - 1, counter_end - reply_end, eval_cursor - counter_end},
                {static_cast<int>(reactions.size()), counters, follows},
                {depth > 1 ? arena[path[1]].key : 0, depth > 2 ? arena[path[2]].key : 0,
                 depth > 3 ? arena[path[3]].key : 0}, cut, additional, pending});
            ++iterations;
            if constexpr (requires { model.fixed_terminal_tree(); }) {
                if (unconfirmed) {
                    const auto& n = arena[root];
                    if (cut || pending || depth != 1 || spent != 1 || hits ||
                        n.sum != static_cast<std::int64_t>(value) * n.visits ||
                        (iterations == 1 && !model.fixed_terminal_tree())) {
                        unconfirmed = 0;
                    } else if (n.visits == 2 && --unconfirmed == 0) {
                        break; // Do not invent samples, reassign credit or skip unseen roots.
                    }
                }
            }
            const int min_tail = (min_canon_visits > 0 && remaining_canon_visits > 1) ? 1 : 2;
            const int physical = budget - trace.nodes_evaluated;
            if (pending || !physical) break;
            // Neither a local quota nor an earlier leaf refund may
            // silently release the new recovery into a previous decision.
            if (physical - held - deferred < min_tail) {
                additional = true;
                deferred = 0;
            }
            if (physical - held < min_tail) {
                held = 0;
                if (physical < min_tail && !(config.last_tree_opening && exact)) break;
                fresh_suffix = true;
                last_opening = physical < min_tail;
            }
        }
        trace.expanded_nodes = static_cast<int>(arena.size()) - 1;
        trace.determinizations_used = std::max(1, iterations);
        trace.final_nodes_spent = trace.nodes_evaluated - trace.screen_nodes_spent;
        int visited_roots = 0;
        for (int i : legal) {
            auto &c = candidates[i];
            if (roots[i] < 0 || arena[roots[i]].visits == 0) {
                c.search_horizon = 1;
                c.allocator_stage_reached = 1;
                continue;
            }
            ++visited_roots;
            const auto &root = arena[roots[i]];
            c.root_visits = root.visits;
            c.belief_draws = root.visits;
            c.opponent_reply_coverage = cand_replies[i];
            c.panel_reply_cap = config.max_adversary_responses;
            c.effective_visits = root.visits;
            c.search_horizon = cand_max_ply[i];
            c.risk_support = root.visits;
            c.allocator_stage_reached = cand_max_ply[i] >= 4 ? 3 : 2;
            c.expected_belief_score = static_cast<int>(root.sum / root.visits);
            c.worst_belief_score = lower_quartile(root, samples);
            model.rank(c);
            model.finish(c, model.notes(screens[i]), actors[i], true);
        }
        trace.adjudication_finalists = visited_roots;
        trace.adjudication_panel_horizon = trace.max_search_depth;
        trace.adjudication_panel_reply_cap = config.max_adversary_responses;
        if (visited_roots > 0) {
            std::erase_if(legal, [&](int i) { return roots[i] < 0 || arena[roots[i]].visits == 0; });
        } else if (iterations) {
            trace.adjudication_mode = "tree_screen_fallback";
            trace.adjudication_panel_reply_cap = 0;
            trace.adjudication_finalists = static_cast<int>(legal.size());
            trace.adjudication_panel_draws = 1;
            for (int i : legal) {
                auto& c = candidates[i];
                c.belief_draws = c.effective_visits = c.risk_support = 1;
                model.finish_screen(c, screens[i]);
            }
        }
    }
    // Equal totals without semantic keys retain the earlier offer.
    const auto best = maximize_completions<0>(legal, -1, [](int) { return 0; },
        [&](int i) { return candidates[i].total_score; },
        [&](int i, int j) {
            if (keys.empty()) return false;
            if (candidates[i].base_score != candidates[j].base_score)
                return candidates[i].base_score > candidates[j].base_score;
            return keys[i] < keys[j];
        });
    trace.chosen_candidate_id = best.levels.front().witness;
    trace.adjudicated = {Comparison::individual, std::move(legal)};
}

} // namespace ew4::search
