#pragma once

#include "results.hpp"
#include "risk.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ew4::search {
struct Limits {
    int max_node_budget;
    int max_adversary_responses;
    int max_candidates;
    int min_canonical_root_visits;
    int close_gap;
    int screen_mode;
    bool single_ply;
    bool use_tree;
    bool staged;
    bool diverse;
    int probe_index = -1; // First optional root, also the legacy single-root interface.
    bool stable_roots = false; // Respect the prefix boundary, then order by the adapter's semantic key.
    bool reject_unresolved = true; // Legacy reproductions can opt out of the incomplete-response guard.
    bool finish_started = false; // Release unused screen slots inside a fixed final draw.
    // Opt in only if the supplied cap limits payments, never the policy.
    // Confirmation of available balance is independent of a payment cap.
    // An adapter can separately certify queries at the actual limit.
    bool extend_final_draws = false;
    bool share_tree_steps = false; // Reserve matched first responses until the old policy stops.
    bool last_tree_opening = false; // Independently test an opening with one remaining credit.
    std::vector<int> further_probes{}; // Sorted input indices from schedule_portfolio.

    bool optional_root(int i) const {
        return i == probe_index || (!further_probes.empty() &&
                                    std::binary_search(further_probes.begin(), further_probes.end(), i));
    }
};

// The first unpaid transition must set a sticky cutoff, even if no
// options are returned. A complete answer may itself be free.
template<class Model>
bool resolves_at_limit(const Model& model) {
    if constexpr (requires { model.resolves_at_limit(); }) return model.resolves_at_limit();
    else return false;
}

// The optional root competes under the same cut as everyone else. If it
// qualifies, retain the ordinary roots that also qualified without it.
// Only ranks are revisited here. All extra work is billed to the same cap.
inline int panel_cut(const std::vector<int>& ranked, const std::vector<int>& scores,
                     int base, int gap, bool allow_close, int capacity, int probe) {
    const int size = static_cast<int>(ranked.size());
    const auto cut = [&](int count, auto index) {
        int k = std::min({count, base, capacity});
        if (allow_close && k > 0 && k < count && k < capacity &&
            static_cast<std::int64_t>(scores[index(k - 1)]) - scores[index(k)] <= gap) ++k;
        return k;
    };
    const int mixed = cut(size, [&](int i) { return ranked[i]; });
    if (probe < 0 || mixed == size || mixed >= capacity) return mixed;
    const auto end = ranked.begin() + mixed;
    const auto pos = std::find(ranked.begin(), end, probe);
    if (pos == end) return mixed;
    const int slot = static_cast<int>(pos - ranked.begin());
    const int ordinary = cut(size - 1, [&](int i) { return ranked[i + (i >= slot)]; });
    return std::min(capacity, std::max(mixed, ordinary + 1));
}

// The mixed cutoff is earned by rank. Restoring a missing ordinary
// competitor may skip several lower-ranked offers. Extending a prefix by
// the number of probes would either admit an unqualified probe or evict
// the very competitor being restored. Do not reorder either fallback pool.
inline std::vector<int> panel_selection(const std::vector<int>& ranked, const std::vector<int>& scores,
                                        int base, int gap, bool allow_close, int capacity, const Limits& limits) {
    if (capacity <= 0) return {};
    const bool multiple = !limits.further_probes.empty();
    const int mixed = panel_cut(ranked, scores, base, gap, allow_close, capacity,
                                multiple ? -1 : limits.probe_index);
    std::vector<int> result(ranked.begin(), ranked.begin() + mixed);
    if (!multiple || mixed == capacity || result.size() == ranked.size()) return result;
    std::vector<int> ordinary;
    for (int i : ranked)
        if (!limits.optional_root(i)) ordinary.push_back(i);
    const int target = panel_cut(ordinary, scores, base, gap, allow_close, capacity, -1);
    const int retained = static_cast<int>(std::count_if(result.begin(), result.end(),
        [&](int i) { return !limits.optional_root(i); }));
    const int end = std::min(target, retained + (capacity - mixed));
    if (end > retained) result.insert(result.end(), ordinary.begin() + retained, ordinary.begin() + end);
    return result;
}

// One path belongs to a single tree visit, or to a single projection
// and draw in the panel. It may outlive many intervening panel entries.
// The adapter alone decides which evidence survives the state change.
// Adapters without a path keep their independent calls.
struct IndependentReplies {
    template<class Model>
    static auto responses(Model& m, const typename Model::State& s, int base, int cap, int& cursor, bool* cut) {
        return m.responses(s, base, cap, cursor, cut);
    }
    template<class Model>
    static auto follow(Model& m, const typename Model::State&, const typename Model::Counter& c,
                       int cap, int& cursor, bool* cut) {
        return m.follow(c, cap, cursor, cut);
    }
};

template<class Model>
auto reply_path() {
    if constexpr (requires { typename Model::ReplyPath; }) return typename Model::ReplyPath{};
    else return IndependentReplies{};
}

// A screen may precede allocation by many other roots. Keep any
// preparation with the exact path that owns the resulting state.
template<class Path, class Model, class State, class Candidate, class Notes>
auto project(Path& path, Model& m, const State& state, Candidate& c, Notes& notes) {
    if constexpr (requires { path.project(m, state, c, notes); }) return path.project(m, state, c, notes);
    else return m.play(state, c, notes);
}

// A pooled draw has a fixed cohort, deterministic order and a common
// scenario. The adapter may reuse paid work within this draw only. Its
// workspace is destroyed even when an incomplete panel is discarded.
struct IndependentRound {
    void finish(bool) {}
    template<class Model, class State, class Candidate, class Notes>
    auto play(Model& m, const State& state, Candidate& c, Notes& notes) {
        return m.play(state, c, notes);
    }
    template<class Path, class Model, class State>
    auto responses(Path& path, Model& m, const State& state, int base, int cap, int& cursor, bool* cut) {
        return path.responses(m, state, base, cap, cursor, cut);
    }
};

template<class Model>
auto final_round(Model& m, int distinct) {
    if constexpr (requires { m.final_round(distinct); }) return m.final_round(distinct);
    else return IndependentRound{};
}

// A final round may report accepted local substitutions. They do not
// reserve admission capacity or earn additional votes. Observe a delta
// even when a later part of the current trial is truncated.
template<class Round>
int recovered_responses(const Round& round) {
    if constexpr (requires { round.recovered_steps(); }) return round.recovered_steps();
    else return 0;
}

// Before admission is settled, a recovered transition must consume the
// original comparison slot. It becomes free for subsequent exploration
// only after the cohort is fixed. A final-only adapter does not opt in.
template<class Model>
auto contender_round(Model& m, int distinct, ReuseCost& credits) {
    if constexpr (requires { m.contender_round(distinct, credits); })
        return m.contender_round(distinct, credits);
    else return IndependentRound{};
}

// Leaf consumers only observe keys and values. Adapters may require the
// precise predecessor and prove reuse on this path. No leaf can be advanced.
template<class Path, class Model, class State, class Reply, class Counter>
auto terminal_responses(Path& path, Model& model, const State& initial, const Reply& first,
                        const Counter& counter, int cap, int& cursor, bool* cut, TerminalCost& cost) {
    if constexpr (requires { path.leaves(model, initial, first, counter, cap, cursor, cut, cost); })
        return path.leaves(model, initial, first, counter, cap, cursor, cut, cost);
    else
        return path.follow(model, initial, counter, cap, cursor, cut);
}

// Admission compares the original workload. The actual cursor only pays
// for fresh work. A path may certify complete, deterministic requests
// answered by another path. Partial subqueries do not count.
template<class Path>
int avoided_probes(const Path& path) {
    if constexpr (requires { path.avoided_probes(); }) return std::max(0, path.avoided_probes());
    return 0;
}

// A draw is shared across the pool. Pay for incomplete draws, but compare
// only panels finished under the same conditions. All domain state is opaque.
template<class Model, class Report>
void halving(Model& model, const Limits& config, const std::vector<int>& feasible_legal, Report& trace) {
    using State = typename Model::State;
    using Binding = typename Model::Binding;
    using Response = typename Model::Response;
    using Counter = typename Model::Counter;
    auto& candidates = trace.candidates;
    const auto observed = model.observed();
    const int limit = std::min(2048, config.max_node_budget);
    const int N = static_cast<int>(feasible_legal.size());
    const bool use_sig_div = config.diverse;
    const int mode = use_sig_div ? 0 : config.screen_mode;
    // Reserve space for canonical roots, normal widening and one extra probe.
    // Unused slots are not evaluated or billed. Oversized pools use their actual width.
    int width = N;
    if (mode) {
        const int widening = limit >= 64 ? static_cast<int>(std::sqrt(limit) / 2) : 0;
        const int capacity = std::clamp(config.max_candidates, 1, limit) + widening + 1;
        width = std::max(N, std::min((limit - trace.nodes_evaluated) / 4, capacity));
    }
    const int budget = limit - (width - N);

    // Canonical order-invariant keys so candidate ordering never alters screening, halving, belief draws, or adjudication.
    std::vector<typename Model::Key> canon_keys(candidates.size());
    for (int i : feasible_legal) canon_keys[i] = model.key(candidates[i]);
    std::vector<int> ordered = feasible_legal;
    std::sort(ordered.begin(), ordered.end(), [&](int a, int b) {
        return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
    });

    // Common Random Numbers (CRN) determinization pool shared identically across all contenders on each draw_idx.
    std::vector<State> dets;
    auto get_det = [&](int draw_idx) -> const State & {
        while (static_cast<int>(dets.size()) <= draw_idx) {
            dets.push_back(model.draw(observed, static_cast<int>(dets.size())));
        }
        return dets[static_cast<std::size_t>(draw_idx)];
    };

    struct DrawCacheEntry {
        decltype(reply_path<Model>()) path;
        bool has_ply1 = false;
        bool has_ply3 = false;
        State after{};
        int base = 0;
        bool has_rx = false;
        Response worst_rx{};
        Counter best_counter{};
        int ply3_val = 0;
        int ply3_replies = 0;
        int contender_cost = 0;
        int final_source = -1;
        int final_value = 0;
        int final_replies = 0;
    };

    using Restore = decltype(trial_checkpoint(model, candidates.front()));
    struct CandTrack {
        std::optional<Restore> restore{};
        typename Model::Notes notes{};
        Binding best_actor{};
        std::optional<int> worst_binding_val{};
        int total_visits = 0;
        int projection = -1;
        int s1_base = 0;
        int s1_val = 0;
        int s1_replies = 0;
        bool s1_ply1_ok = false;
        bool s1_ply2_ok = false;
        std::vector<int> s2_vals{};
        int s2_replies = 0;
        std::vector<int> s3_vals{};
        int s3_replies = 0;
        std::map<int, DrawCacheEntry> cache{};
    };
    std::vector<CandTrack> track(candidates.size());
    // A play may annotate a proposal before another root truncates the
    // same draw. Discard those annotations along with the excluded values.
    const auto settle = [&](const std::vector<int>& pool, bool complete) {
        if (!config.reject_unresolved) return;
        for (int i : pool) {
            auto& restore = track[i].restore;
            if (!complete && restore) (*restore)();
            restore.reset();
        }
    };

    auto pick_worst_rx = [&](const std::vector<Response> &rxs) -> const Response * {
        if (rxs.empty()) return nullptr;
        const Response *best = &rxs[0];
        for (std::size_t k = 1; k < rxs.size(); ++k) {
            if (model.value(rxs[k]) < model.value(*best) ||
                (model.value(rxs[k]) == model.value(*best) && model.key(rxs[k]) < model.key(*best))) {
                best = &rxs[k];
            }
        }
        return best;
    };

    // -------------------------------------------------------------------------
    // Stage 1: Cheap comparable Ply-1 screening of ALL N feasible roots on common det_0
    // (1 node per root; cached and reused in Stage 2 so zero work is discarded and
    // sufficient budget remains for multi-draw Ply-4 finalist adjudication).
    // -------------------------------------------------------------------------
    const int s1_before = trace.nodes_evaluated;
    const int screen_ply = 1;
    const int screen_rc = 0;
    const auto &det0 = get_det(0);
    bool all_s1_ply2_complete = false;
    for (int i : ordered) {
        auto &c = candidates[static_cast<std::size_t>(i)];
        auto &tk = track[static_cast<std::size_t>(i)];
        model.begin(c);
        if (trace.nodes_evaluated >= budget) {
            continue;
        }
        int cursor = trace.nodes_evaluated + 1; // +1 for Ply-1 on det_0
        auto &ce = tk.cache[0];
        auto [after, base] = project(ce.path, model, det0, c, tk.notes);
        tk.s1_ply1_ok = true;
        tk.s1_base = base;
        tk.s1_val = base;
        c.base_score = base;
        model.screened(c);
        ce.has_ply1 = true;
        ce.after = std::move(after);
        ce.base = base;

        const int spent = std::max(1, cursor - trace.nodes_evaluated);
        trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
        c.nodes_evaluated += spent;
        record_event(trace, Trial{Phase::screen, i, 0, cursor - 1, cursor, budget, 0, base, true});
        ++tk.total_visits;
    }
    trace.screen_nodes_spent = trace.nodes_evaluated - s1_before;

    const int effective_s1_ply = all_s1_ply2_complete ? 2 : screen_ply;
    const int effective_s1_rc = all_s1_ply2_complete ? screen_rc : 0;
    trace.max_search_depth = std::max(trace.max_search_depth, effective_s1_ply);

    // Filter to roots that completed Stage 1 (all N unless budget < N) and rank strictly on comparable Stage-1 panel.
    std::vector<int> s1_pool;
    s1_pool.reserve(ordered.size());
    std::vector<int> s1_scores(candidates.size(), std::numeric_limits<int>::min() / 2);
    for (int i : ordered) {
        const auto &tk = track[static_cast<std::size_t>(i)];
        if (!tk.s1_ply1_ok) continue;
        s1_pool.push_back(i);
        const int val = all_s1_ply2_complete ? tk.s1_val : tk.s1_base;
        const auto sc = model.score(candidates[static_cast<std::size_t>(i)], {val});
        s1_scores[static_cast<std::size_t>(i)] = sc.total_score;
    }
    std::sort(s1_pool.begin(), s1_pool.end(), [&](int a, int b) {
        const int sa = s1_scores[static_cast<std::size_t>(a)];
        const int sb = s1_scores[static_cast<std::size_t>(b)];
        if (sa != sb) return sa > sb;
        const int ba = track[static_cast<std::size_t>(a)].s1_base;
        const int bb = track[static_cast<std::size_t>(b)].s1_base;
        if (ba != bb) return ba > bb;
        return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
    });

    // Sequential Halving #1: eliminate clearly inferior roots, keeping close contenders symmetrically.
    const int ranked_width = mode ? width : static_cast<int>(s1_pool.size());
    const int mandatory = width <= limit / 20
                              ? static_cast<int>(s1_pool.size())
                              : std::min(static_cast<int>(s1_pool.size()), std::clamp((ranked_width + 1) / 2, 3, 5));
    const int rem_after_s1 = budget - trace.nodes_evaluated;
    auto admitted = panel_selection(s1_pool, s1_scores, mandatory, config.close_gap,
                                    mandatory < 6 && rem_after_s1 >= (mandatory + 1) * 11,
                                    rem_after_s1 / 6, config);
    const int k1 = static_cast<int>(admitted.size());
    std::vector<int> s2_pool;
    if (k1 >= 2) {
        if (use_sig_div && k1 < static_cast<int>(s1_pool.size())) {
            s2_pool.reserve(static_cast<std::size_t>(k1));
            std::set<typename Model::Signature> seen_sigs;
            std::vector<int> deferred;
            deferred.reserve(s1_pool.size());
            for (int idx : s1_pool) {
                const auto sig = model.signature(candidates[idx]);
                if (seen_sigs.insert(sig).second) {
                    s2_pool.push_back(idx);
                    if (static_cast<int>(s2_pool.size()) == k1) break;
                } else {
                    deferred.push_back(idx);
                }
            }
            for (int idx : deferred) {
                if (static_cast<int>(s2_pool.size()) == k1) break;
                s2_pool.push_back(idx);
            }
        } else {
            s2_pool = std::move(admitted);
            if (mode == 2 && k1 > mandatory)
                s2_pool.back() = model.close_slot(candidates, s1_pool, s1_scores, static_cast<std::size_t>(mandatory));
        }
        std::sort(s2_pool.begin(), s2_pool.end(), [&](int a, int b) {
            return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
        });
    }

    // -------------------------------------------------------------------------
    // Stage 2: Deepen S2 contenders on shared Ply-3 (reply_cap = 4) over det_0 [, det_1].
    // -------------------------------------------------------------------------
    // Screening, identity and admission stay per offer. Only the adapter can
    // certify identical raw transitions for every common draw, including all
    // replies, and no further play annotations needed by the receiving offer.
    // Never infer this from a tie, a diversity signature or an incomplete row.
    int distinct = 0;
    for (int i : s2_pool) {
        int source = i;
        if constexpr (requires { model.same_projection(candidates[i], candidates[i]); }) {
            for (int j : s2_pool) {
                if (j == i) break;
                if (track[j].projection == j && track[i].s1_base == track[j].s1_base &&
                    model.same_projection(candidates[i], candidates[j])) {
                    source = j;
                    break;
                }
            }
        }
        track[i].projection = source;
        distinct += source == i;
    }

    const int s2_before = trace.nodes_evaluated;
    const int full_rc = config.max_adversary_responses;
    int stage2_draws = 0;
    int ordinary_avoided = 0, probe_avoided = 0;
    int deferred = 0, probe_deferred = 0;
    // Keep one admission allowance per offer, even when their forecasts
    // are interchangeable. Include requests already answered by a route
    // cache in the producer's nominal cost. None of this bills a node.
    const auto reserve_avoided = [&](int i, int cost) {
        auto& avoided = config.optional_root(i) ? probe_avoided : ordinary_avoided;
        avoided += std::min(limit - avoided, cost);
    };
    const auto admission_left = [&] {
        return budget - trace.nodes_evaluated - deferred - ordinary_avoided - probe_avoided;
    };

    auto run_ply3_draw_for_pool = [&](const std::vector<int> &pool, int draw_idx) -> bool {
        const auto &det = get_det(draw_idx);
        ReuseCost credits(true);
        auto round = contender_round(model, distinct, credits);
        std::vector<int> trial_vals(pool.size(), 0);
        std::vector<int> trial_replies(pool.size(), 0);
        bool all_ok = true;
        for (std::size_t idx = 0; idx < pool.size(); ++idx) {
            const int i = pool[idx];
            auto &c = candidates[static_cast<std::size_t>(i)];
            auto &tk = track[static_cast<std::size_t>(i)];
            auto &ce = track[tk.projection].cache[draw_idx];
            const int before = trace.nodes_evaluated;
            if (tk.projection != i) {
                // The producer occurs first in this pool. Failure breaks the
                // loop before any consumer can read an incomplete result.
                reserve_avoided(i, ce.contender_cost);
                trial_vals[idx] = ce.ply3_val;
                trial_replies[idx] = ce.ply3_replies;
                ++tk.total_visits;
                record_event(trace, Trial{Phase::contender, i, draw_idx, before, before, budget, 3,
                                          ce.ply3_val, true, tk.projection});
                continue;
            }
            bool trunc = false;

            // Start and stop at the old logical cursor, including a
            // possible cut in the middle of a batch of reusable steps.
            int cursor = before + deferred;
            const int prior = credits.hits();
            const int reused = ce.has_ply1 ? 1 : 0;
            if (!ce.has_ply1) {
                if (cursor >= budget) {
                    trunc = true;
                } else {
                    ++cursor;
                    typename Model::Notes dummy_notes;
                    if (config.reject_unresolved) tk.restore.emplace(trial_checkpoint(model, c));
                    auto [after, base] = project(ce.path, model, det, c, dummy_notes);
                    ce.has_ply1 = true;
                    ce.after = std::move(after);
                    ce.base = base;
                }
            }
            int val = ce.base;
            int rep_cnt = 0;
            if (!trunc) {
                auto rxs = cursor < budget ? round.responses(ce.path, model, ce.after, ce.base, budget, cursor, &trunc)
                                           : (trunc = true, std::vector<Response>{});
                ce.contender_cost = std::min(limit, avoided_probes(ce.path));
                reserve_avoided(i, ce.contender_cost);
                rep_cnt = static_cast<int>(rxs.size());
                if (!trunc) {
                    if (const auto *wrx = pick_worst_rx(rxs)) {
                        auto best_c = model.best(*wrx, budget, cursor, &trunc);
                        if (!trunc) {
                            val = std::min(ce.base, model.value(best_c));
                            ce.has_ply3 = true;
                            ce.has_rx = true;
                            ce.worst_rx = *wrx;
                            ce.best_counter = std::move(best_c);
                            ce.ply3_val = val;
                            ce.ply3_replies = rep_cnt;
                        }
                    } else {
                        ce.has_ply3 = true;
                        ce.has_rx = false;
                        ce.ply3_val = ce.base;
                        ce.ply3_replies = 0;
                        val = ce.base;
                    }
                }
            }
            round.finish(!trunc);
            const int nominal = cursor - before - deferred;
            const int returned = credits.hits() - prior;
            const int spent = nominal - returned;
            deferred += returned;
            if (config.optional_root(i)) probe_deferred += returned;
            if (spent > 0) {
                trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
                c.nodes_evaluated += spent;
            }
            // An alias represents all of its source's original work.
            ce.contender_cost += nominal;
            record_event(trace, Trial{Phase::contender, i, draw_idx, before, trace.nodes_evaluated,
                                      budget, reused, val, !trunc, -1, 0, returned});
            if (trunc) {
                all_ok = false;
                break;
            }
            ++tk.total_visits;
            trial_vals[idx] = val;
            trial_replies[idx] = rep_cnt;
        }
        settle(pool, all_ok);
        record_event(trace, Panel{Phase::contender, draw_idx, static_cast<int>(pool.size()), all_ok});
        if (all_ok) {
            for (std::size_t idx = 0; idx < pool.size(); ++idx) {
                const int i = pool[idx];
                auto &c = candidates[static_cast<std::size_t>(i)];
                auto &tk = track[static_cast<std::size_t>(i)];
                tk.s2_vals.push_back(trial_vals[idx]);
                tk.s2_replies += trial_replies[idx];
                const auto &ce = track[tk.projection].cache.at(draw_idx);
                if (ce.has_rx && (!tk.worst_binding_val || trial_vals[idx] < *tk.worst_binding_val)) {
                    tk.worst_binding_val = trial_vals[idx];
                    model.bind(c, ce.base, ce.worst_rx, ce.best_counter, draw_idx, tk.best_actor);
                } else if (!ce.has_rx) {
                    model.uncontested(c);
                }
            }
            trace.max_search_depth = std::max(trace.max_search_depth, 3);
        }
        return all_ok;
    };

    if (!s2_pool.empty()) {
        if (run_ply3_draw_for_pool(s2_pool, 0)) {
            stage2_draws = 1;
            // Only spend a second Stage-2 Ply-3 draw when ample budget remains to ALSO
            // complete >= 2 full Ply-4 draws in Stage 3 (e.g., high-budget references).
            if (admission_left() >= static_cast<int>(s2_pool.size()) * 10 + 40) {
                if (run_ply3_draw_for_pool(s2_pool, 1)) {
                    stage2_draws = 2;
                }
            }
        }
    }
    trace.contender_nodes_spent = trace.nodes_evaluated - s2_before;

    // -------------------------------------------------------------------------
    // Stage 3: Select finalists F and adjudicate on shared Ply-4 (reply_cap = 4) panel.
    // -------------------------------------------------------------------------
    const int s3_before = trace.nodes_evaluated;
    std::vector<int> finalists;
    std::vector<int> s2_scores(candidates.size(), std::numeric_limits<int>::min() / 2);
    int stage3_draws = 0;
    const bool allow_ply4_stage = (config.max_node_budget >= 64);

    if (stage2_draws >= 1) {
        for (int i : s2_pool) {
            const auto sc =
                model.score(candidates[static_cast<std::size_t>(i)], track[static_cast<std::size_t>(i)].s2_vals);
            s2_scores[static_cast<std::size_t>(i)] = sc.total_score;
        }
        std::sort(s2_pool.begin(), s2_pool.end(), [&](int a, int b) {
            const int sa = s2_scores[static_cast<std::size_t>(a)];
            const int sb = s2_scores[static_cast<std::size_t>(b)];
            if (sa != sb) return sa > sb;
            const int ba = track[static_cast<std::size_t>(a)].s1_base;
            const int bb = track[static_cast<std::size_t>(b)].s1_base;
            if (ba != bb) return ba > bb;
            return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
        });
        // Plan for two shared draws. If a draw is truncated, only the
        // last complete common panel can decide the winner.
        // Route reuse can buy more common draws below. Letting it change
        // admission too can instead take draws away from the original pool.
        const int remaining = admission_left();
        // Test the ordinary close cutoff without the optional contender's
        // deep work. Its screen stays charged. No credit goes into the
        // search cursor. Every admitted finalist shares the actual draws.
        const int target = 3 * (stage2_draws * 5 + 13);
        bool allow_third = remaining >= target;
        if (!allow_third && config.probe_index >= 0 && remaining / 9 >= 3) {
            int extra = probe_deferred + probe_avoided;
            for (int i : s2_pool)
                if (config.optional_root(i)) extra += candidates[i].nodes_evaluated - 1;
            allow_third = target - extra <= remaining;
        }
        finalists = panel_selection(s2_pool, s2_scores, 2, 20, allow_third, std::max(2, remaining / 9), config);
        std::sort(finalists.begin(), finalists.end(), [&](int a, int b) {
            return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
        });

        // A contender's producer need not qualify. On each final draw the
        // first surviving member pays, even if the earlier producer was cut.
        int final_width = static_cast<int>(finalists.size());
        if (distinct < static_cast<int>(s2_pool.size())) {
            std::set<int> inputs;
            for (int i : finalists) inputs.insert(track[i].projection);
            final_width = static_cast<int>(inputs.size());
        }
        // Vacant screen slots keep admission comparable. Once a final
        // draw has started its cohort is fixed, so it can use those slots
        // to finish. The old start gate governs the original prefix.
        const int final_limit = mode == 1 && config.finish_started ? limit : budget;
        // Some adapters can distinguish an empty answer from an unpaid
        // query even with no credit left. Every unpaid transition must
        // signal truncation. Keep the positive-balance guard otherwise.
        const bool exact = config.extend_final_draws && config.reject_unresolved && resolves_at_limit(model);
        const auto required = [exact](int n) { return n > 0 ? n + int(!exact) : 0; };
        auto run_ply4_draw_for_finalists = [&](int draw_idx, bool extension = false) -> bool {
            const bool query_at_limit = extension && exact;
            int unseen = final_width;
            const auto &det = get_det(draw_idx);
            auto round = final_round(model, final_width);
            std::vector<int> trial_vals(finalists.size(), 0);
            std::vector<int> trial_replies(finalists.size(), 0);
            bool all_ok = true;
            for (std::size_t idx = 0; idx < finalists.size(); ++idx) {
                const int i = finalists[idx];
                auto &c = candidates[static_cast<std::size_t>(i)];
                auto &tk = track[static_cast<std::size_t>(i)];
                auto &ce = track[tk.projection].cache[draw_idx];
                int cursor = trace.nodes_evaluated;
                if (ce.final_source >= 0) {
                    trial_vals[idx] = ce.final_value;
                    trial_replies[idx] = ce.final_replies;
                    ++tk.total_visits;
                    record_event(trace, Trial{Phase::final_panel, i, draw_idx, cursor, cursor, final_limit, 4,
                                              ce.final_value, true, ce.final_source});
                    continue;
                }
                // Each fresh producer pays one opening. Only hold the
                // extra confirmation credit if the adapter needs it.
                --unseen;
                const int charge_limit = final_limit - (extension ? required(unseen) : 0);
                bool trunc = false;

                const int previous_reads = recovered_responses(round);
                const int reused = ce.has_ply3 ? 3 : ce.has_ply1 ? 1 : 0;
                if (!ce.has_ply3) {
                    if (!ce.has_ply1) {
                        if (cursor >= charge_limit) {
                            trunc = true;
                        } else {
                            ++cursor;
                            typename Model::Notes dummy_notes;
                            if (config.reject_unresolved) tk.restore.emplace(trial_checkpoint(model, c));
                            auto [after, base] = round.play(model, det, c, dummy_notes);
                            ce.has_ply1 = true;
                            ce.after = std::move(after);
                            ce.base = base;
                        }
                    }
                    if (!trunc) {
                        const auto responses = [&] {
                            if (reused) return ce.path.responses(model, ce.after, ce.base, charge_limit, cursor, &trunc);
                            return round.responses(ce.path, model, ce.after, ce.base, charge_limit, cursor, &trunc);
                        };
                        auto rxs = (cursor < final_limit || query_at_limit) ? responses()
                            : (trunc = true, std::vector<Response>{});
                        const int rc2 = static_cast<int>(rxs.size());
                        if (!trunc) {
                            if (const auto *wrx = pick_worst_rx(rxs)) {
                                auto best_c = model.best(*wrx, charge_limit, cursor, &trunc);
                                if (!trunc) {
                                    ce.has_ply3 = true;
                                    ce.has_rx = true;
                                    ce.worst_rx = *wrx;
                                    ce.best_counter = std::move(best_c);
                                    ce.ply3_val = std::min(ce.base, model.value(ce.best_counter));
                                    ce.ply3_replies = rc2;
                                }
                            } else {
                                ce.has_ply3 = true;
                                ce.has_rx = false;
                                ce.ply3_val = ce.base;
                                ce.ply3_replies = 0;
                            }
                        }
                    }
                }

                int val = ce.ply3_val;
                int rep_tot = ce.ply3_replies;
                TerminalCost terminal(false, charge_limit < final_limit || query_at_limit);
                if (!trunc && ce.has_rx) {
                    auto next = (cursor < final_limit || query_at_limit)
                        ? terminal_responses(ce.path, model, ce.after, ce.worst_rx, ce.best_counter,
                                             charge_limit, cursor, &trunc, terminal)
                        : (trunc = true, std::vector<Response>{});
                    rep_tot += static_cast<int>(next.size());
                    if (!trunc) {
                        if (const auto *wf = pick_worst_rx(next)) {
                            val = followup_score(val, model.value(ce.best_counter), model.value(*wf));
                        }
                    }
                }

                const int spent = cursor - trace.nodes_evaluated;
                if (spent > 0) {
                    trace.nodes_evaluated = std::min(final_limit, trace.nodes_evaluated + spent);
                    c.nodes_evaluated += spent;
                }
                record_event(trace, Trial{Phase::final_panel, i, draw_idx, cursor - spent, cursor,
                                          charge_limit, reused, val, !trunc, -1, terminal.hits(),
                                          recovered_responses(round) - previous_reads});
                if (!reused) round.finish(!trunc);
                if (trunc) {
                    all_ok = false;
                    break;
                }
                ce.final_source = i;
                ce.final_value = val;
                ce.final_replies = rep_tot;
                ++tk.total_visits;
                trial_vals[idx] = val;
                trial_replies[idx] = rep_tot;
            }
            settle(finalists, all_ok);
            record_event(trace, Panel{Phase::final_panel, draw_idx, static_cast<int>(finalists.size()), all_ok});
            if (all_ok) {
                for (std::size_t idx = 0; idx < finalists.size(); ++idx) {
                    const int i = finalists[idx];
                    auto &tk = track[static_cast<std::size_t>(i)];
                    tk.s3_vals.push_back(trial_vals[idx]);
                    tk.s3_replies += trial_replies[idx];
                    // Binding is also an effect. With two contender draws,
                    // the first upgraded draw can still be rejected if the
                    // second fails. Publish in original draw order only
                    // after the whole required prefix has been upgraded.
                    if (config.reject_unresolved && draw_idx + 1 < stage2_draws) continue;
                    const int first = config.reject_unresolved && draw_idx + 1 == stage2_draws ? 0 : draw_idx;
                    for (int d = first; d <= draw_idx; ++d) {
                        const auto& ce = track[tk.projection].cache.at(d);
                        if (ce.has_rx && (!tk.worst_binding_val || tk.s3_vals[d] < *tk.worst_binding_val)) {
                            tk.worst_binding_val = tk.s3_vals[d];
                            model.bind(candidates[i], ce.base, ce.worst_rx, ce.best_counter, d, tk.best_actor);
                        }
                    }
                }
                trace.max_search_depth = std::max(trace.max_search_depth, 4);
            }
            return all_ok;
        };

        if (allow_ply4_stage) {
            bool upgraded_all_s2 = true;
            for (int d = 0; d < stage2_draws; ++d) {
                if (!run_ply4_draw_for_finalists(d)) {
                    upgraded_all_s2 = false;
                    break;
                }
                ++stage3_draws;
            }
            int next_draw = stage2_draws;
            while (upgraded_all_s2 && next_draw < 64) {
                const bool extension = budget - trace.nodes_evaluated < final_width * 9;
                // Only previously unstarted draws have exactly one paid
                // opening per distinct projection. Do not resume a partial
                // contender draw or change the allowance of the old prefix.
                if (extension && (!config.extend_final_draws || !config.reject_unresolved ||
                                  next_draw != static_cast<int>(dets.size()) ||
                                  final_limit - trace.nodes_evaluated < required(final_width))) break;
                // Preserve the first two complete comparisons when affordable.
                // The adapter must prove that all remaining trials are constant,
                // including bindings, tie order and score under repetition.
                // A mismatch vetoes its proof. Matching values alone prove nothing.
                if constexpr (requires { model.constant_panel(); }) {
                    if (next_draw == 2 && model.constant_panel() &&
                        std::all_of(finalists.begin(), finalists.end(), [&](int i) {
                            const auto& values = track[i].s3_vals;
                            return values[0] == values[1];
                        })) break;
                }
                // A rule may certify a stronger lower bound from the
                // sampled view alone. Never ask for a transition or a score
                // to calculate it. Keep the original prefix unconditionally.
                if constexpr (requires(const Model& m, const State& state) {
                    m.minimum_panel_cost(state, final_width);
                }) {
                    if (extension && std::as_const(model).minimum_panel_cost(get_det(next_draw), final_width) >
                                         final_limit - trace.nodes_evaluated) break;
                }
                if (!run_ply4_draw_for_finalists(next_draw, extension)) break;
                ++stage3_draws;
                ++next_draw;
            }
        }
    }
    trace.final_nodes_spent = trace.nodes_evaluated - s3_before;

    // -------------------------------------------------------------------------
    // Final Adjudication: Strictly common-condition shared panel across finalists
    // (or explicit comparable fallback if budget could not complete deeper panel).
    // -------------------------------------------------------------------------
    const bool use_stage3_panel = (stage3_draws >= 1 && stage3_draws >= stage2_draws);
    const bool use_stage2_panel = (!use_stage3_panel && stage2_draws >= 1);

    std::vector<int> adj_pool;
    if (use_stage3_panel) {
        trace.adjudication_mode = "staged_shared_panel_ply4";
        trace.adjudication_panel_draws = stage3_draws;
        trace.adjudication_panel_horizon = 4;
        trace.adjudication_panel_reply_cap = full_rc;
        adj_pool = finalists;
    } else if (use_stage2_panel) {
        trace.adjudication_mode = "staged_shared_panel_ply3_fallback";
        trace.adjudication_panel_draws = stage2_draws;
        trace.adjudication_panel_horizon = 3;
        trace.adjudication_panel_reply_cap = full_rc;
        adj_pool = (mode || finalists.empty()) ? s2_pool : finalists;
    } else {
        trace.adjudication_mode = "staged_comparable_screen_fallback";
        trace.adjudication_panel_draws = 1;
        trace.adjudication_panel_horizon = effective_s1_ply;
        trace.adjudication_panel_reply_cap = effective_s1_rc;
        adj_pool = s1_pool;
    }
    trace.adjudication_finalists = static_cast<int>(adj_pool.size());
    trace.determinizations_used = std::max(1, static_cast<int>(dets.size()));
    trace.expanded_nodes = trace.nodes_evaluated;

    // Populate every candidate's final telemetry strictly from its own highest completed comparable stage.
    std::set<int> s2_set(s2_pool.begin(), s2_pool.end());
    std::set<int> f_set(finalists.begin(), finalists.end());
    for (int i : s1_pool) {
        auto &c = candidates[static_cast<std::size_t>(i)];
        const auto &tk = track[static_cast<std::size_t>(i)];
        c.root_visits = tk.total_visits;
        if (use_stage3_panel && f_set.contains(i) && static_cast<int>(tk.s3_vals.size()) == stage3_draws) {
            const auto sc = model.score(c, tk.s3_vals);
            c.expected_belief_score = sc.expected_val;
            c.worst_belief_score = sc.worst_val;
            c.total_score = sc.total_score;
            c.belief_draws = stage3_draws;
            c.opponent_reply_coverage = tk.s3_replies;
            c.panel_reply_cap = full_rc;
            c.effective_visits = stage3_draws;
            c.search_horizon = 4;
            c.risk_support = stage3_draws;
            c.allocator_stage_reached = 3;
        } else if (stage2_draws >= 1 && s2_set.contains(i) && static_cast<int>(tk.s2_vals.size()) == stage2_draws) {
            const auto sc = model.score(c, tk.s2_vals);
            c.expected_belief_score = sc.expected_val;
            c.worst_belief_score = sc.worst_val;
            c.total_score = sc.total_score;
            c.belief_draws = stage2_draws;
            c.opponent_reply_coverage = tk.s2_replies;
            c.panel_reply_cap = full_rc;
            c.effective_visits = stage2_draws;
            c.search_horizon = 3;
            c.risk_support = stage2_draws;
            c.allocator_stage_reached = 2;
        } else {
            const int val = all_s1_ply2_complete ? tk.s1_val : tk.s1_base;
            const auto sc = model.score(c, {val});
            c.expected_belief_score = sc.expected_val;
            c.worst_belief_score = sc.worst_val;
            c.total_score = sc.total_score;
            c.belief_draws = 1;
            c.opponent_reply_coverage = all_s1_ply2_complete ? tk.s1_replies : 0;
            c.panel_reply_cap = effective_s1_rc;
            c.effective_visits = 1;
            c.search_horizon = effective_s1_ply;
            c.risk_support = 1;
            c.allocator_stage_reached = 1;
        }
        model.finish(c, tk.notes, tk.best_actor, true);
    }

    // Both early preferences and final alternatives use the *final* common
    // scores here. A discarded screen leader can have unsupported descendants.
    const auto score = [&](int i) { return candidates[i].total_score; };
    const auto prefer = [&](int i, int j) {
        if (candidates[i].base_score != candidates[j].base_score)
            return candidates[i].base_score > candidates[j].base_score;
        return canon_keys[i] < canon_keys[j];
    };
    if constexpr (requires { trace.screen_path; model.common_prefix(canon_keys[0], canon_keys[0]); }) {
        const int first = s1_pool.front();
        trace.screen_path = maximize_completions<decltype(trace.screen_path)::depth>(adj_pool, first,
            [&](int i) { return model.common_prefix(canon_keys[first], canon_keys[i]); }, score, prefer);
        trace.chosen_candidate_id = trace.screen_path.levels.front().witness;
    } else {
        const auto best = maximize_completions<0>(adj_pool, -1, [](int) { return 0; }, score, prefer);
        trace.chosen_candidate_id = best.levels.front().witness;
    }
    trace.adjudicated = {Comparison::shared, std::move(adj_pool)};
}

} // namespace ew4::search
