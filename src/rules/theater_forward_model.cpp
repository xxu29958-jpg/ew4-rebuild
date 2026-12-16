#include "search/adversary.hpp"
#include "algorithms/allocation.hpp"
#include "algorithms/forecast.hpp"
#include "rules/theater_forward_internal.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/theater_diplomacy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <tuple>
#include <utility>

namespace ew4::rules::theater_search {

void refresh_sector_bayes(AbstractSectorState& sector, int index) noexcept {
    const int n = std::clamp(sector.subfront_count, 1, 2);
    const int k = std::clamp(index, 0, n - 1);
    auto& line = sector.sim_subfronts[static_cast<std::size_t>(k)];
    const bool same_order = sector.order_march_turns > 0 && k == sector.primary_subfront &&
                            line.mission == sector.mission &&
                            (line.mission != FrontMission::advance || line.state.target_tile == sector.target_tile);
    const int turns = same_order ? sector.order_march_turns : std::max(1, (line.state.best_target_distance + 2) / 3);
    update_subfront_bayesian(line, n, opening_peer_pressure(sector, k, false), turns,
                             same_order && sector.order_naval_barrier, same_order && sector.order_stalled, false);
    sync_sector_totals_from_subfronts(sector);
}

void shift_landing_force(const CombatSnapshot& board, AbstractSectorState& sector, int delta) {
    if (sector.order_march_turns <= 0 || !delta) return;
    const int before = sector.land_own_strength;
    sector.land_own_strength = sat_add_int(before, delta);
    if (sector.mission != FrontMission::advance || (before > 0) == (sector.land_own_strength > 0)) return;
    sector.order_naval_barrier = sector.land_own_strength <= 0 && inland_target(board, sector.target_tile);
}

constexpr unsigned require_arrival = 1u, require_credit = 2u;

template<class Routes>
ReachableActor pick_reachable_enemy(const CombatSnapshot& board, Routes& reach_cache,
                                    const AbstractSectorState& s, int dst_tile, bool calibrated, int horizon,
                                    const AbstractTheaterWorld* border_world, EnemySelections::Scan* evidence = nullptr) {
    if (dst_tile < 0 || dst_tile >= board.grid.tile_count()) return {};
    const auto allowed = [&](int tile, int front) {
        return !evidence || evidence->accepts((tile == dst_tile ? require_arrival : 0u) |
                                              (front == -2 ? require_credit : 0u));
    };
    if (s.lead_enemy_unit_id != 0 && s.lead_enemy_tile >= 0 && allowed(s.lead_enemy_tile, s.lead_enemy_front)) {
        const int lead_eta = reach_cache.route_attack(s.lead_enemy_tile, dst_tile).turns;
        if (lead_eta < 99) {
            ReachableActor lead{s.lead_enemy_unit_id, s.lead_enemy_tile, s.lead_enemy_strength, lead_eta, false};
            lead.accounted_front = s.lead_enemy_front;
            return lead;
        }
    }
    if (!calibrated) return {};
    auto scan = [&](const std::vector<SectorActor>& pool, int skip_tile, ReachableActor& best) {
        for (const auto& actor : pool) {
            if (actor.id == 0 || actor.tile < 0 || (!actor.is_virtual && actor.tile == skip_tile)) continue;
            if (!allowed(actor.tile, actor.accounted_front)) continue;
            if (best.id != 0 && actor.strength < best.strength) continue;
            const std::int64_t range_pad = std::max<std::int64_t>(2, actor.max_range);
            if (static_cast<std::int64_t>(board.grid.distance(actor.tile, dst_tile)) >
                static_cast<std::int64_t>(actor.movement) * horizon + range_pad) {
                continue;
            }
            const int eta =
                actor.is_virtual
                    ? reach_cache
                          .route_virtual(actor.tile, dst_tile, actor.owner, actor.category, actor.movement,
                                         actor.transported, true, actor.min_range, actor.max_range)
                          .turns
                    : reach_cache.route_attack(actor.tile, dst_tile).turns;
            if (eta < 99 && (best.id == 0 || actor.strength > best.strength ||
                             (actor.strength == best.strength && (eta < best.eta ||
                              (eta == best.eta && actor.id < best.id))))) {
                best = {actor.id, actor.tile, actor.strength, eta, actor.is_virtual, actor.owner, actor.category,
                        actor.movement, actor.transported, actor.min_range, actor.max_range, actor.accounted_front};
            }
        }
    };
    ReachableActor best{};
    scan(s.visible_enemies, s.lead_enemy_tile, best);
    if (best.id == 0 && border_world != nullptr) {
        for (const auto& other : border_world->sectors) {
            if (other.sector == s.sector) continue;
            scan(other.visible_enemies, -1, best);
        }
    }
    return best;
}

// Use the selector itself to describe its all-miss path. If its first
// successful request existed, it would be on this same path (all earlier
// requests failed). Thus an identical paid empty set disproves a success.
struct DescribeRoutes {
    std::vector<ResponseFailures::Request>& requests;
    ReachabilityCache::Route route_attack(int from, int to) {
        requests.push_back({from, to});
        return {};
    }
    ReachabilityCache::Route route_virtual(int from, int to, int owner, ArmyCategory category, int movement,
                                          bool transported, bool attack_only, int min_range, int max_range) {
        requests.push_back({from, to, true, owner, category, movement, transported, attack_only, min_range, max_range});
        return {};
    }
};

// Sector strength, supply and intent affect which reaction is requested.
// Actor selection itself depends on the roster below, the requested target
// and predicates, and the immutable board and routes bound by TheaterModel.
bool same_response_roster(const AbstractTheaterWorld& a, const AbstractTheaterWorld& b) {
    if (a.legacy_eval != b.legacy_eval || a.sampled != b.sampled || a.sectors.size() != b.sectors.size())
        return false;
    for (std::size_t i = 0; i < a.sectors.size(); ++i) {
        const auto& x = a.sectors[i];
        const auto& y = b.sectors[i];
        if (x.sector != y.sector || x.lead_enemy_unit_id != y.lead_enemy_unit_id ||
            x.lead_enemy_tile != y.lead_enemy_tile || x.lead_enemy_front != y.lead_enemy_front ||
            x.lead_enemy_strength != y.lead_enemy_strength || x.lead_enemy_movement != y.lead_enemy_movement ||
            x.visible_enemies != y.visible_enemies) return false;
    }
    return true;
}

std::vector<SimulatedReaction> enumerate_and_simulate_opponent_reactions(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country, ReachabilityCache& reach_cache,
    const AbstractTheaterWorld& post_action, int post_action_eval, const CombatCountrySnapshot& nation,
    const JointSearchConfig& config, int& nodes_evaluated, bool* budget_truncated,
    EnemySelections* record, const EnemySelections* inherited, ResponseFailures* failures, int* avoided, LocalReplies* parts,
    SharedReactions* shared) {
    if (avoided) *avoided = 0;
    const bool calibrated = !post_action.legacy_eval;
    const bool bayes = post_action.use_bayesian_eval && !post_action.legacy_eval;
    const int reinforcement = defs.ai_ablation.operator_trial.reinforcement(country);
    const bool arriving_only = (reinforcement & 1) != 0;
    // A second enumeration has its own table. Inherited misses cannot
    // displace evidence collected on this pass. Each lookup includes the
    // source, target and the requirements of this particular reaction.
    const bool active = CandidateDecision::active(country);
    EnemySelections absent(active);
    const bool share = active && post_action.sampled && calibrated && failures &&
                       &failures->routes == &reach_cache && failures->country == country;
    if (shared && (!share || !shared->applies(failures, config.reserve_reach_turns))) shared = nullptr;
    const auto failed_routes = [&](std::size_t source, int target, EnemySelections::Scan& scan, bool record_miss) {
        if (!share) return false;
        const auto& sector = post_action.sectors[source];
        const std::array group{sector.sector, target, config.reserve_reach_turns};
        const auto describe = [&](auto& out) {
            DescribeRoutes trace{out};
            pick_reachable_enemy(board, trace, sector, target, calibrated, config.reserve_reach_turns, nullptr, &scan);
        };
        if (!record_miss) return failures->paid.excludes(group, describe);
        failures->paid.record_empty(group, describe);
        return false;
    };
    const auto mark_empty = [&](unsigned need, std::size_t source, int target, const auto&... filters) {
        absent.record_empty(source, target, filters...);
        EnemySelections::Scan scan(need);
        failed_routes(source, target, scan, true);
    };
    const auto excludes = [&](std::size_t source, int target, unsigned need) {
        return absent.excludes(source, target, need) || (active && inherited && inherited->excludes(source, target, need));
    };
    // Recover the exact local predicate evidence a paid miss would have
    // left. Otherwise a later reaction can claim the same saving twice.
    const auto proven = [&](std::size_t source, int target, unsigned need) {
        if (excludes(source, target, need)) return true;
        EnemySelections::Scan scan(need);
        if (!failed_routes(source, target, scan, false)) return false;
        absent.record_empty(source, target, scan);
        return true;
    };
    // A single reaction can try several sources. Count one avoided probe
    // only when the whole charged request was answered by prior evidence.
    const auto skip = [&](const auto& exhausted) {
        if (exhausted(excludes)) return true;
        if (!share || !exhausted(proven)) return false;
        if (avoided) ++*avoided;
        return true;
    };
    const auto skip_single = [&](std::size_t source, int target) {
        return skip([&](const auto& empty) { return empty(source, target, 0u); });
    };
    std::vector<SimulatedReaction> sims;
    const auto composed = [&](int sector, std::string_view kind) {
        if (!parts) return false;
        auto r = shared ? parts->recover(*shared, sector, kind, post_action_eval, nodes_evaluated,
                                         config.max_node_budget)
                        : parts->leaf(sector, kind, post_action_eval, nodes_evaluated, config.max_node_budget);
        if (!r) return false;
        sims.push_back(std::move(*r));
        return true;
    };

    auto snapshot_pre_reaction = [](AbstractSectorState& sec_st) {
        sec_st.pre_reaction_own_strength = sec_st.own_strength;
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            sec_st.sim_subfronts[static_cast<std::size_t>(k)].pre_reaction_own_strength =
                sec_st.sim_subfronts[static_cast<std::size_t>(k)].state.own_strength;
        }
    };

    std::vector<std::size_t> sector_order(post_action.sectors.size());
    for (std::size_t i = 0; i < post_action.sectors.size(); ++i) sector_order[i] = i;
    if (bayes) {
        std::stable_sort(sector_order.begin(), sector_order.end(), [&](std::size_t ia, std::size_t ib) {
            const auto& a = post_action.sectors[ia];
            const auto& b = post_action.sectors[ib];
            const std::int64_t wa = static_cast<std::int64_t>(a.enemy_strength) +
                                    static_cast<std::int64_t>(a.home_thinned_amount) * 2 +
                                    (a.city_threatened ? 200 : 0);
            const std::int64_t wb = static_cast<std::int64_t>(b.enemy_strength) +
                                    static_cast<std::int64_t>(b.home_thinned_amount) * 2 +
                                    (b.city_threatened ? 200 : 0);
            return wa > wb;
        });
    }

    for (std::size_t si : sector_order) {
        // Pressure order includes threatened cities and the debit on stripped fronts.
        // Once the response portfolio is full, do not simulate discarded low-pressure theaters.
        if (static_cast<int>(sims.size()) >= config.max_adversary_responses) break;
        const auto& s = post_action.sectors[si];
        if (s.player_owned || (s.enemy_strength <= 0 && !(calibrated && s.target_unobserved_prior >= 50))) continue;
        absent.begin_source(si);
        const int n_sf = std::clamp(s.subfront_count, 1, 2);
        const int pri_idx = std::clamp(s.primary_subfront, 0, n_sf - 1);
        const auto& pri_ro = s.sim_subfronts[static_cast<std::size_t>(pri_idx)];

        // Reaction A: Exploit thinned flank / counterattack against exposed home or outnumbered sector/sub-front.
        const int home = s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile;
        const bool subfront_outnumbered =
            bayes && pri_ro.state.enemy_strength > 0 &&
            static_cast<std::int64_t>(pri_ro.state.enemy_strength) * 5 >
                static_cast<std::int64_t>(pri_ro.state.own_strength) * 2;
        if (s.enemy_strength > 0 &&
            (static_cast<std::int64_t>(s.enemy_strength) * 5 > static_cast<std::int64_t>(s.own_strength) * 2 ||
             s.home_thinned_amount > 0 || subfront_outnumbered) &&
            !skip_single(si, home) &&
            !composed(s.sector, s.home_thinned_amount > 0 ? "exploit_thinned_flank" : "counterattack")) {
            if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;
            const std::string kind = s.home_thinned_amount > 0 ? "exploit_thinned_flank" : "counterattack";
            const int dst_tile = home;
            const auto actor = pick_reachable_enemy(board, reach_cache, s, dst_tile, calibrated,
                                                    config.reserve_reach_turns, nullptr);
            if (!actor.id) mark_empty(0u, si, dst_tile);
            const int eta = actor.eta;
            const bool land_fallback =
                calibrated && actor.id != 0 && actor.tile != s.lead_enemy_tile && dst_tile >= 0 &&
                dst_tile < board.grid.tile_count() && board.tiles[dst_tile].terrain_id != 1;
            const int reaction_enemy =
                land_fallback ? std::min(s.enemy_strength, std::max(actor.strength, s.land_enemy_strength))
                              : s.enemy_strength;
            if (actor.id && eta < 99 &&
                (!land_fallback ||
                 static_cast<std::int64_t>(reaction_enemy) * 5 > static_cast<std::int64_t>(s.own_strength) * 2 ||
                 s.home_thinned_amount > 0 || subfront_outnumbered)) {
                AbstractTheaterWorld w = post_action;
                auto* tgt = w.find(s.sector);
                snapshot_pre_reaction(*tgt);
                if (bayes) {
                    if (actor.id != 0 && eta < 99 && eta <= config.reserve_reach_turns) {
                        const int eta_pct =
                            eta <= 1 ? 100 : (eta == 2 ? 60 : (eta == 3 ? 30 : 15));
                        auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                        const int strike_foe = std::min(reaction_enemy, std::max(actor.strength, pri.state.enemy_strength / 2));
                        const int shock_rate =
                            (pri.mission == FrontMission::defend && tgt->home_thinned_amount == 0)
                                ? 8
                                : (tgt->home_thinned_amount > 0 ? 22 : (pri.mission == FrontMission::advance ? 14 : 12));
                        const std::int64_t strike_damage_wide =
                            (static_cast<std::int64_t>(strike_foe) * shock_rate * eta_pct) / 10000LL;
                        const int strike_damage =
                            static_cast<int>(std::min<std::int64_t>(pri.state.own_strength, strike_damage_wide));
                        pri.state.own_strength = std::max(0, pri.state.own_strength - strike_damage);
                        const std::int64_t conc_boost =
                            (static_cast<std::int64_t>(actor.strength) * 18LL * eta_pct) / 10000LL;
                        pri.state.enemy_strength = sat_add_int(pri.state.enemy_strength, conc_boost);
                        pri.state.geometry.flank_exposure_pct = std::min(
                            100, pri.state.geometry.flank_exposure_pct +
                                     ((tgt->home_thinned_amount > 0 ? 20 : 10) * eta_pct) / 100);
                        refresh_sector_bayes(*tgt, pri_idx);
                    }
                } else {
                    const int eta_scale = (!calibrated || eta >= 99) ? 100 : std::max(55, 100 - 12 * (eta - 1));
                    const std::int64_t raw_damage =
                        tgt->mission == FrontMission::defend && tgt->home_thinned_amount == 0
                            ? std::min<std::int64_t>(tgt->own_strength, static_cast<std::int64_t>(reaction_enemy) / 6 + 10)
                            : std::min<std::int64_t>(
                                  tgt->own_strength,
                                  static_cast<std::int64_t>(reaction_enemy) / 3 +
                                      (tgt->home_thinned_amount > 0 ? 45 : 15) +
                                      (tgt->mission == FrontMission::advance ? 25 : 0));
                    const int strike_damage = static_cast<int>((raw_damage * eta_scale) / 100LL);
                    tgt->own_strength = std::max(0, tgt->own_strength - strike_damage);
                    const int base_city_defense =
                        (tgt->mission == FrontMission::defend && tgt->home_thinned_amount == 0 && tgt->own_strength > 0)
                            ? std::min(tgt->own_strength / 2, tgt->key_city_value / 3)
                            : 0;
                    const int city_defense = (base_city_defense * tgt->key_city_defense_permille) / 1000;
                    const std::int64_t fort_defense =
                        tgt->mission == FrontMission::defend
                            ? static_cast<std::int64_t>(tgt->own_strength) / 4 + city_defense +
                                  tgt->commander_defense_mod * 3
                            : 0;
                    const std::int64_t total_def =
                        static_cast<std::int64_t>(tgt->own_strength) + fort_defense +
                        (tgt->city_threatened ? tgt->allied_strength / 3 : tgt->allied_strength / 2);
                    if (tgt->key_city_tile >= 0 && total_def * 5 < static_cast<std::int64_t>(reaction_enemy) * 2) {
                        tgt->key_city_held = false;
                    }
                    if (tgt->mission == FrontMission::advance && tgt->own_strength < reaction_enemy) {
                        tgt->target_captured = false;
                    }
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation,
                    parts ? parts->record() : nullptr);
                const auto drop = search::score_drop(post_action_eval, eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, dst_tile, kind, actor.id, actor.tile, dst_tile, eta},
                    std::move(w), eval, actor});
                if (parts) parts->complete(sims.back(), shared);
            }
        }

        // Reaction B: Interdict extended supply line behind advancing or stressed column.
        const int link_tile = s.interrupted_link_tile >= 0 ? s.interrupted_link_tile : home;
        if ((s.mission == FrontMission::advance || s.supply_health < 85) && s.enemy_strength >= 80 &&
            !skip_single(si, link_tile) && !composed(s.sector, "cut_supply")) {
            if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;
            const auto actor = pick_reachable_enemy(board, reach_cache, s, link_tile, calibrated,
                                                    config.reserve_reach_turns, nullptr);
            if (!actor.id) mark_empty(0u, si, link_tile);
            const bool land_fallback =
                calibrated && actor.id != 0 && actor.tile != s.lead_enemy_tile && link_tile >= 0 &&
                link_tile < board.grid.tile_count() && board.tiles[link_tile].terrain_id != 1;
            const int link_enemy =
                land_fallback ? std::min(s.enemy_strength, std::max(actor.strength, s.land_enemy_strength))
                              : s.enemy_strength;
            if (actor.id && actor.eta < 99 && (!land_fallback || link_enemy >= 80)) {
                AbstractTheaterWorld w = post_action;
                auto* tgt = w.find(s.sector);
                snapshot_pre_reaction(*tgt);
                const bool well_supplied_core = !s.supply_cut && s.supply_health >= 90 && s.own_strength >= link_enemy;
                if (bayes) {
                    if (actor.id != 0 && actor.eta <= 3) {
                        const int eta_pct = actor.eta <= 1 ? 100 : (actor.eta == 2 ? 65 : 35);
                        const int front = tgt->link_front();
                        auto& linked = tgt->sim_subfronts[static_cast<std::size_t>(front)];
                        if (!well_supplied_core && actor.eta <= 2) linked.supply_cut = true;
                        const int sup_drop = ((well_supplied_core ? 10 : 22) * eta_pct) / 100;
                        linked.state.supply_health = std::max(10, linked.state.supply_health - sup_drop);
                        const int loss_pct = ((well_supplied_core ? 4 : 9) * eta_pct) / 100;
                        linked.state.own_strength =
                            static_cast<int>((static_cast<std::int64_t>(linked.state.own_strength) * (100 - loss_pct)) / 100LL);
                        refresh_sector_bayes(*tgt, front);
                    }
                } else {
                    if (!well_supplied_core) tgt->supply_cut = true;
                    tgt->supply_health = std::max(10, tgt->supply_health - (well_supplied_core ? 14 : 28));
                    tgt->own_strength = static_cast<int>(
                        (static_cast<std::int64_t>(tgt->own_strength) * (well_supplied_core ? 92LL : 85LL)) / 100LL);
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation,
                    parts ? parts->record() : nullptr);
                const auto drop = search::score_drop(post_action_eval, eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, link_tile, "cut_supply", actor.id, actor.tile, link_tile, actor.eta},
                    std::move(w), eval, actor});
                if (parts) parts->complete(sims.back(), shared);
            }
        }

        // Reaction C: Shift enemy theater reserves to block an ongoing offensive objective.
        // s.target_captured combines both subfronts. A secondary success can be
        // unrelated to the tile which a reinforcer would actually approach.
        bool threatened_objective = s.target_captured || (bayes && pri_ro.p_siege_capture >= 0.35f);
        if (bayes && (reinforcement & 2)) {
            const auto& other = s.sim_subfronts[static_cast<std::size_t>(1 - pri_idx)];
            // Keep a real threat when both fronts converge on the same tile.
            // The explicit primary-only trial remains available without the candidate.
            const bool shared_capture = CandidateDecision::active(country) && n_sf == 2 &&
                                        other.state.target_tile == s.target_tile && other.target_captured;
            threatened_objective = s.target_tile >= 0 && s.target_tile < board.grid.tile_count() &&
                                   pri_ro.state.target_tile == s.target_tile &&
                                   (pri_ro.target_captured || pri_ro.p_siege_capture >= 0.35f || shared_capture);
        }
        // Only an actually skipped class may still supply a later, less
        // restricted reaction. Record a fresh scan per paid source and target.
        const unsigned local_filters = arriving_only ? require_arrival : 0u;
        const bool balance = bayes && (reinforcement & 4);
        const unsigned donor_filters = local_filters | (balance ? require_credit : 0u);
        const auto can_supply = [&](const AbstractSectorState& other) {
            return !other.player_owned && other.sector != s.sector && other.enemy_strength > 80;
        };
        // Stop at the first unknown source, in the same order as selection.
        // A witness there can prevent later sources from ever being queried.
        const auto sources_exhausted = [&](const auto& empty) {
            for (std::size_t j = 0; j < post_action.sectors.size(); ++j)
                if (can_supply(post_action.sectors[j]) && !empty(j, s.target_tile, donor_filters)) return false;
            return empty(si, s.target_tile, local_filters);
        };
        if (s.enemy_strength > 0 && s.mission == FrontMission::advance && threatened_objective && !skip(sources_exhausted)) {
            if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;
            // Selection uses the immutable roster. A miss still costs a node,
            // but needs neither a projected world nor an evaluation.
            ReachableActor donor{};
            auto donor_index = post_action.sectors.size();
            int donor_transferred = 0;
            int source_front = -1;
            int balanced_transfer = 0;
            const auto arrival_percent = [](int eta) {
                return eta <= 1 ? 100 : (eta == 2 ? 70 : (eta == 3 ? 45 : 25));
            };

            // Opponent reinforcement draws down enemy reserves in another sector if one exists.
            for (std::size_t j = 0; j < post_action.sectors.size(); ++j) {
                const auto& other = post_action.sectors[j];
                if (can_supply(other) && !excludes(j, s.target_tile, donor_filters)) {
                    EnemySelections::Scan scan(donor_filters);
                    const auto candidate = pick_reachable_enemy(board, reach_cache, other, s.target_tile, calibrated,
                                                                config.reserve_reach_turns, nullptr, &scan);
                    if (!candidate.id) mark_empty(donor_filters, j, s.target_tile, scan);
                    if (candidate.id != 0 && candidate.eta < 99) {
                        const int strength = std::min(other.enemy_strength, candidate.strength);
                        if (balance) {
                            source_front = candidate.accounted_front;
                            // Only a fixture without a roster may infer the source from a final anchor.
                            if (source_front == -1)
                                source_front = resolve_subfront_for_tile(board, post_action, other, candidate.tile);
                            if (source_front < 0 || source_front >= std::clamp(other.subfront_count, 1, 2)) continue;
                            const auto& src = other.sim_subfronts[static_cast<std::size_t>(source_front)];
                            const auto& dst = pri_ro;
                            const int arriving = static_cast<int>(
                                (static_cast<std::int64_t>(strength) * arrival_percent(candidate.eta)) / 100LL);
                            balanced_transfer = algorithms::transfer_limit<3>(
                                arriving, {src.state.enemy_strength, src.initial_enemy_strength, other.enemy_strength},
                                {dst.state.enemy_strength, dst.initial_enemy_strength, s.enemy_strength});
                            if (balanced_transfer <= 0) continue;
                            // Debit the selected line once, after ETA adjustment. The sector
                            // aggregate will be derived from the two subfronts below.
                        }
                        donor = candidate;
                        donor_index = j;
                        donor_transferred = strength;
                        break;
                    }
                }
            }
            if (donor.id == 0 && !excludes(si, s.target_tile, local_filters)) {
                EnemySelections::Scan scan(local_filters);
                donor = pick_reachable_enemy(board, reach_cache, s, s.target_tile, calibrated,
                                             config.reserve_reach_turns, nullptr, &scan);
                if (!donor.id) mark_empty(local_filters, si, s.target_tile, scan);
            }
            if (donor.id && donor.eta < 99) {
                AbstractTheaterWorld w = post_action;
                auto* tgt = &w.sectors[si];
                snapshot_pre_reaction(*tgt);
                auto* donor_sec = donor_index < w.sectors.size() ? &w.sectors[donor_index] : nullptr;
                if (donor_sec && !balance) {
                    donor_sec->enemy_strength -= donor_transferred;
                    tgt->enemy_strength = sat_add_int(tgt->enemy_strength, donor_transferred);
                }
                if (bayes) {
                    const int eta_pct = arrival_percent(donor.eta);
                    if (donor_sec && donor_sec->sector >= 0 && donor_transferred > 0) {
                        int eff_xfer =
                            static_cast<int>((static_cast<std::int64_t>(donor_transferred) * eta_pct) / 100LL);
                        auto& pri_dst = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                        const int index = balance ? source_front : std::clamp(
                            donor_sec->primary_subfront, 0, std::clamp(donor_sec->subfront_count, 1, 2) - 1);
                        auto& src = donor_sec->sim_subfronts[static_cast<std::size_t>(index)];
                        if (balance) {
                            eff_xfer = balanced_transfer;
                            // Carry the casualty baseline as well. Retreat is not attrition.
                            src.initial_enemy_strength -= eff_xfer;
                            pri_dst.initial_enemy_strength += eff_xfer;
                        }
                        src.state.enemy_strength = std::max(0, src.state.enemy_strength - eff_xfer);
                        refresh_sector_bayes(*donor_sec, index);
                        pri_dst.state.enemy_strength = sat_add_int(pri_dst.state.enemy_strength, eff_xfer);
                    } else if (donor.strength > 0) {
                        auto& pri_dst = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                        const std::int64_t reinf_boost =
                            (static_cast<std::int64_t>(donor.strength) * 25LL * eta_pct) / 10000LL;
                        pri_dst.state.enemy_strength = sat_add_int(pri_dst.state.enemy_strength, reinf_boost);
                    }
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                    const int own_trim = (5 * eta_pct) / 100;
                    pri.state.own_strength =
                        static_cast<int>((static_cast<std::int64_t>(pri.state.own_strength) * (100 - own_trim)) / 100LL);
                    refresh_sector_bayes(*tgt, pri_idx);
                } else if ((static_cast<std::int64_t>(tgt->own_strength) + tgt->commander_attack_mod * 2) * 2 <
                           static_cast<std::int64_t>(tgt->enemy_strength) * 5) {
                    tgt->target_captured = false;
                    tgt->own_strength = static_cast<int>((static_cast<std::int64_t>(tgt->own_strength) * 85LL) / 100LL);
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                const auto drop = search::score_drop(post_action_eval, eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, s.target_tile, "reinforce_defense", donor.id, donor.tile,
                                     s.target_tile, donor.eta},
                    std::move(w), eval, donor});
            }
        }

        // Reaction D: Envelop exposed salient when advancing under low reconnaissance confidence (< 80).
        if (s.mission == FrontMission::advance && s.intel_confidence < 80 &&
            (s.enemy_strength >= 60 || (calibrated && s.target_unobserved_prior >= 50))) {
            const int dst_tile = s.target_tile >= 0 ? s.target_tile : s.key_city_tile;
            // This reaction alone can infer an actor when the ordinary selection is empty.
            const auto can_infer = [&] {
                return !post_action.sampled && calibrated && dst_tile >= 0 && dst_tile < board.grid.tile_count() &&
                       board.tiles[dst_tile].construction && s.target_unobserved_prior >= 50;
            };
            const bool known_empty = skip_single(si, dst_tile);
            if (known_empty && !can_infer()) continue;
            if (composed(s.sector, "envelop_exposed_salient")) continue;
            if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;
            auto actor = known_empty ? ReachableActor{} :
                pick_reachable_enemy(board, reach_cache, s, dst_tile, calibrated, config.reserve_reach_turns, nullptr);
            if (!known_empty && !actor.id) mark_empty(0u, si, dst_tile);
            if ((actor.id == 0 || actor.eta >= 99) && can_infer()) {
                const int ghost_owner = board.tiles[dst_tile].country.value_or(-1);
                actor = ReachableActor{kSyntheticGhostBit | static_cast<std::uint64_t>(dst_tile), dst_tile,
                                       s.target_unobserved_prior, 1, true, ghost_owner, ArmyCategory::infantry, 6,
                                       false};
            }
            if (!actor.id || actor.eta >= 99) continue;
            AbstractTheaterWorld w = post_action;
            auto* tgt = &w.sectors[si];
            snapshot_pre_reaction(*tgt);
            const std::int64_t ambush =
                static_cast<std::int64_t>(100 - s.intel_confidence) +
                static_cast<std::int64_t>(std::max(tgt->enemy_strength, tgt->target_unobserved_prior)) / 4;
            if (bayes) {
                auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                pri.state.own_strength =
                    static_cast<int>(std::max<std::int64_t>(0, static_cast<std::int64_t>(pri.state.own_strength) - ambush / 3));
                pri.state.supply_health = std::max(15, pri.state.supply_health - 10);
                pri.state.geometry.flank_exposure_pct = std::min(100, pri.state.geometry.flank_exposure_pct + 20);
                refresh_sector_bayes(*tgt, pri_idx);
            } else {
                tgt->own_strength =
                    static_cast<int>(std::max<std::int64_t>(0, static_cast<std::int64_t>(tgt->own_strength) - ambush));
                tgt->supply_health = std::max(15, tgt->supply_health - 18);
                if (tgt->own_strength < std::max(tgt->enemy_strength, tgt->target_unobserved_prior)) tgt->target_captured = false;
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation,
                parts ? parts->record() : nullptr);
            const auto drop = search::score_drop(post_action_eval, eval);
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, dst_tile, "envelop_exposed_salient", actor.id, actor.tile, dst_tile,
                                 actor.eta},
                std::move(w), eval, actor});
            if (parts) parts->complete(sims.back(), shared);
        }
    }

    std::erase_if(sims, [](const SimulatedReaction& r) { return r.response.actor_unit_id == 0 || r.response.eta_rounds == 99; });
    std::sort(sims.begin(), sims.end(), [](const SimulatedReaction& a, const SimulatedReaction& b) {
        return std::tie(b.response.estimated_pressure, a.response.target_sector, a.response.kind) <
               std::tie(a.response.estimated_pressure, b.response.target_sector, b.response.kind);
    });
    if (static_cast<int>(sims.size()) > config.max_adversary_responses) {
        sims.resize(static_cast<std::size_t>(config.max_adversary_responses));
    }
    if (record) *record = absent;
    return sims;
}

CounteractionOutcome simulate_best_friendly_counteraction(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country, ReachabilityCache& reach_cache,
    const SimulatedReaction& reaction, const CombatCountrySnapshot& nation, const JointSearchConfig& config,
    int& nodes_evaluated, std::vector<CounteractionOutcome>* alternatives, bool* budget_truncated) {
    const int sec_id = reaction.response.target_sector;
    const auto* sec = reaction.world.find(sec_id);
    const int default_to = sec ? (sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile) : -1;
    // Preserve the no-op value even when the projected loss leaves no actor
    // to name. Other sectors and the pre-reaction withdrawal remain available.
    const bool active = CandidateDecision::active(country);
    const bool holds = sec && (!active || sec->own_strength > 0);
    CounteractionOutcome best{"hold_line", reaction.world, reaction.post_reaction_eval,
                              holds ? sec->lead_own_unit_id : 0, holds ? sec->lead_own_tile : -1,
                              holds ? sec->lead_own_tile : -1, 1, true};
    if (alternatives) alternatives->push_back(best);
    auto consider = [&](CounteractionOutcome option) {
        if (alternatives) alternatives->push_back(option);
        if (option.post_counter_eval > best.post_counter_eval) best = std::move(option);
    };
    if (!sec) return best;

    const bool calibrated = !reaction.world.legacy_eval;
    const bool bayes = reaction.world.use_bayesian_eval && !reaction.world.legacy_eval;
    const int sec_pri_idx = std::clamp(sec->primary_subfront, 0, std::clamp(sec->subfront_count, 1, 2) - 1);

    // Counter 1: Commit available uncommitted operational reserves from another safe AI sector
    // (never double-counting units already fighting in `sec_id`; always debits donor `own_strength`).
    {
        const bool balance = bayes && (defs.ai_ablation.operator_trial.reinforcement(country) & 32);
        constexpr algorithms::ArrivalValue arrival{99, 45, 45, 12, 78};
        int available_pool = 0;
        int donor_sector = -1;
        std::uint64_t donor_unit_id = 0;
        int donor_from_tile = -1;
        int donor_eta = 99;
        ArmyCategory donor_cat = ArmyCategory::infantry;

        for (const auto& cand_sec : reaction.world.sectors) {
            if (cand_sec.player_owned || cand_sec.sector == sec_id) continue;
            if (cand_sec.uncommitted_reserve_strength <= 0) continue;
            const std::int64_t excess = static_cast<std::int64_t>(cand_sec.own_strength) - cand_sec.enemy_strength;
            if (cand_sec.enemy_strength > 0 && excess < cand_sec.uncommitted_reserve_strength / 2) continue;

            // Price the march only after the source can pay. A depleted best
            // unit must not mask another reachable donor or provide free cover.
            const auto available = [&](std::uint64_t id, int tile, int strength, int eta) {
                if (!balance) return strength;
                const int index = reserve_source_front(board, reaction.world, cand_sec, id, tile);
                if (index < 0) return 0;
                const auto& line = cand_sec.sim_subfronts[static_cast<std::size_t>(index)];
                const int debit = std::min({strength, cand_sec.own_strength, cand_sec.uncommitted_reserve_strength,
                                            line.state.own_strength, line.initial_own_strength});
                return debit > 0 && arrival(debit, eta) > 0 ? debit : 0;
            };
            std::uint64_t picked_id = 0;
            int picked_tile = -1;
            int picked_strength = 0;
            int picked_eta = 99;
            ArmyCategory picked_cat = ArmyCategory::infantry;
            if (cand_sec.best_uncommitted_tile >= 0) {
                const int eta = reach_cache.route(cand_sec.best_uncommitted_tile, default_to).turns;
                if (eta < 99 && board.tiles[cand_sec.best_uncommitted_tile].unit) {
                    picked_id = cand_sec.best_uncommitted_unit_id != 0 ? cand_sec.best_uncommitted_unit_id
                                                                       : cand_sec.lead_own_unit_id;
                    picked_tile = cand_sec.best_uncommitted_tile;
                    picked_strength = available(picked_id, picked_tile, board.tiles[picked_tile].unit->strength, eta);
                    if (balance && !picked_strength) picked_tile = -1;
                    picked_cat = defs.armies.at(board.tiles[cand_sec.best_uncommitted_tile].unit->definition_index).category;
                    picked_eta = eta;
                }
            }
            if (picked_tile < 0 && calibrated && default_to >= 0) {
                for (const auto& res : cand_sec.uncommitted_reserves) {
                    if (res.tile < 0 || res.tile == cand_sec.best_uncommitted_tile || !board.tiles[res.tile].unit) continue;
                    if (board.grid.distance(res.tile, default_to) > res.movement * config.reserve_reach_turns + 1) continue;
                    const int eta = reach_cache.route(res.tile, default_to).turns;
                    if (eta >= 99) continue;
                    const int strength = available(res.id, res.tile, res.strength, eta);
                    if (balance && !strength) continue;
                    if (picked_tile < 0 || strength > picked_strength ||
                        (strength == picked_strength && eta < picked_eta)) {
                        picked_id = res.id;
                        picked_tile = res.tile;
                        picked_strength = strength;
                        picked_cat = res.category;
                        picked_eta = eta;
                    }
                }
            }
            if (picked_tile < 0) continue;
            const int transfer = std::min(picked_strength, cand_sec.own_strength);
            if (transfer > available_pool) {
                available_pool = transfer;
                donor_sector = cand_sec.sector;
                donor_unit_id = picked_id;
                donor_from_tile = picked_tile;
                donor_eta = picked_eta;
                donor_cat = picked_cat;
            }
        }
        if (available_pool > 0 && donor_sector >= 0) {
            if (search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) {
            AbstractTheaterWorld w = reaction.world;
            const bool landing = active && bayes &&
                ((donor_cat != ArmyCategory::navy && donor_cat != ArmyCategory::fort) ||
                 (board.tiles[donor_from_tile].unit && board.tiles[donor_from_tile].unit->transported));
            if (auto* src = w.find(donor_sector)) {
                src->own_strength = std::max(0, src->own_strength - available_pool);
                src->uncommitted_reserve_strength = std::max(0, src->uncommitted_reserve_strength - available_pool);
                if (bayes) {
                    const int dsf = balance ? reserve_source_front(board, w, *src, donor_unit_id, donor_from_tile)
                                            : resolve_subfront_for_tile(board, w, *src, donor_from_tile);
                    auto& src_ssf = src->sim_subfronts[static_cast<std::size_t>(dsf)];
                    src_ssf.state.own_strength = std::max(0, src_ssf.state.own_strength - available_pool);
                    src_ssf.initial_own_strength = std::max(0, src_ssf.initial_own_strength - available_pool);
                    adjust_arms_for_reserve(src_ssf.state.own_arms, donor_cat, -available_pool);
                    if (landing) shift_landing_force(board, *src, -available_pool);
                    refresh_sector_bayes(*src, dsf);
                }
            }
            const int dst_tile = sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile;
            const int eta = donor_eta < 99 ? donor_eta : reach_cache.route(donor_from_tile, dst_tile).turns;
            if (auto* tgt = w.find(sec_id)) {
                const int add_str = arrival(available_pool, eta);
                if (bayes) {
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                    pri.state.own_strength = sat_add_int(pri.state.own_strength, add_str);
                    pri.initial_own_strength = sat_add_int(pri.initial_own_strength, add_str);
                    pri.state.geometry.flank_exposure_pct = std::max(0, pri.state.geometry.flank_exposure_pct - 15);
                    adjust_arms_for_reserve(pri.state.own_arms, donor_cat, add_str);
                    if (landing) shift_landing_force(board, *tgt, add_str);
                    refresh_sector_bayes(*tgt, sec_pri_idx);
                } else {
                    const bool was_held = tgt->key_city_held;
                    tgt->own_strength = sat_add_int(tgt->own_strength, add_str);
                    if (tgt->key_city_tile >= 0) {
                        const std::int64_t eff = static_cast<std::int64_t>(tgt->own_strength) + tgt->allied_strength / 3;
                        const std::int64_t foe_s = tgt->enemy_strength;
                        if (was_held ? (eff * 5 >= foe_s * 2) : (eff * 4 >= foe_s * 3)) {
                            tgt->key_city_held = true;
                        }
                    }
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (alternatives || eval > best.post_counter_eval) {
                consider(CounteractionOutcome{"counter_reinforce", std::move(w), eval, donor_unit_id, donor_from_tile,
                                            dst_tile, eta});
            }
            }
        }
    }

    auto resolve_own_actor = [&](const AbstractSectorState& own_sec, int dst_tile) -> ReachableActor {
        if (own_sec.lead_own_tile >= 0) {
            const int eta = reach_cache.route(own_sec.lead_own_tile, dst_tile).turns;
            if (eta < 99) return {own_sec.lead_own_unit_id, own_sec.lead_own_tile, own_sec.own_strength, eta};
        }
        if (calibrated && own_sec.land_lead_tile >= 0 && own_sec.land_lead_tile != own_sec.lead_own_tile) {
            const int eta = reach_cache.route(own_sec.land_lead_tile, dst_tile).turns;
            if (eta < 99) return {own_sec.land_lead_unit_id, own_sec.land_lead_tile, own_sec.land_own_strength, eta};
        }
        return {};
    };

    auto eval_depth_fallback = [&]() {
        // Counter 2 (Honest Withdrawal): Trade exposed forward space for real rearward fallback line.
        // STRICT INVARIANTS under calibrated Bayesian mode:
        //  - Requires true rearward depth: strategic_depth_hexes >= 2 && fallback_corridor_width >= 2 && valid depth_fallback_tile
        //  - NEVER fabricates phantom strength: post_withdraw_own <= pre_reaction_own via calibrated withdrawal_survival ratio
        //  - Honestly trades forward city hold probability (p_front_hold reduced, key_city_held = false)
        if (bayes) {
            const auto& pri_ro = sec->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
            // This alternative withdraws the line before the forecast loss.
            if (active && pri_ro.pre_reaction_own_strength <= 0) return;
            const auto& geom = pri_ro.state.geometry;
            const bool real_rear_depth =
                geom.strategic_depth_hexes >= 2 && geom.fallback_corridor_width >= 2 && geom.depth_fallback_tile >= 0;
            const bool pressured = !pri_ro.key_city_held || pri_ro.p_front_hold < 0.50f ||
                                   static_cast<std::int64_t>(pri_ro.state.own_strength) * 3 <
                                       static_cast<std::int64_t>(pri_ro.state.enemy_strength) * 2;
            if (real_rear_depth && pressured) {
                if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) return;
                AbstractTheaterWorld w = reaction.world;
                if (auto* tgt = w.find(sec_id)) {
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                    const int pre_own = std::max(0, pri.pre_reaction_own_strength);
                    AbstractSubFront wdr_sf = pri.state;
                    wdr_sf.own_strength = pre_own;
                    const int other_foe =
                        (tgt->subfront_count == 2)
                            ? tgt->sim_subfronts[static_cast<std::size_t>(1 - sec_pri_idx)].state.enemy_strength
                            : 0;
                    const auto fv_wdr = build_subfront_combat_features(
                        wdr_sf, FrontMission::regroup, pri.commander_attack_mod, pri.commander_defense_mod, 1,
                        pri.supply_cut, pri.isolated_units, tgt->subfront_count, other_foe, pri.target_unobserved_prior);
                    const auto pred_wdr = default_calibrated_combat_model().predict_all(fv_wdr);
                    const double retention = std::clamp(static_cast<double>(pred_wdr.withdrawal_survival_mean), 0.20, 0.95);
                    const int surviving_own = std::clamp(
                        static_cast<int>(std::lround(static_cast<double>(pre_own) * retention)), 0, pre_own);
                    pri.state.own_strength = surviving_own;
                    pri.p_front_hold = std::min(pri.p_front_hold * 0.25f, 0.20f);
                    pri.key_city_held = false;
                    pri.p_siege_capture = 0.0f;
                    pri.target_captured = false;
                    pri.advance_momentum_f = 0.0f;
                    pri.state.supply_health = std::min(100, pri.state.supply_health + 10);
                    pri.supply_cut = false;
                    pri.predictive_sigma = pred_wdr.withdrawal_survival_epistemic_std;
                    sync_sector_totals_from_subfronts(*tgt);
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                if (alternatives || eval > best.post_counter_eval) {
                    const int fb_to = geom.depth_fallback_tile;
                    const auto actor = resolve_own_actor(*sec, fb_to);
                    if (actor.eta < 99) {
                        consider(CounteractionOutcome{"depth_fallback", std::move(w), eval, actor.id, actor.tile, fb_to,
                                                    actor.eta});
                    }
                }
            }
            return;
        }
        // Legacy uncalibrated Lanchester fallback (preserved strictly for ablation comparison).
        if ((!sec->key_city_held ||
             static_cast<std::int64_t>(sec->own_strength) * 3 < static_cast<std::int64_t>(sec->enemy_strength) * 2) &&
            sec->depth_fallback_value > 0) {
            if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) return;
            AbstractTheaterWorld w = reaction.world;
            if (auto* tgt = w.find(sec_id)) {
                tgt->own_strength = sat_add_int(tgt->own_strength, std::min(60, tgt->depth_fallback_value));
                tgt->supply_health = std::min(100, tgt->supply_health + 12);
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation) + std::min(28, sec->depth_fallback_value / 2);
            if (alternatives || eval > best.post_counter_eval) {
                const int fb_to = sec->depth_fallback_tile >= 0 ? sec->depth_fallback_tile : sec->key_city_tile;
                const auto actor = resolve_own_actor(*sec, fb_to);
                if (actor.eta < 99) consider(CounteractionOutcome{"depth_fallback", std::move(w), eval, actor.id,
                                            actor.tile, fb_to, actor.eta});
            }
        }
    };

    auto eval_restore_link = [&]() {
        // Counter 3: Reopen cut supply corridor using local detachments / mobile screen.
        if (sec->supply_cut) {
            // Unassigned units are already part of this sector. Their starting
            // roster cannot pay twice or replenish losses in the response.
            const std::int64_t available = static_cast<std::int64_t>(sec->own_strength) +
                                           (active ? 0 : sec->uncommitted_reserve_strength);
            const bool funded = available >= sec->enemy_strength / 2;
            const int link_to = sec->interrupted_link_tile >= 0 ? sec->interrupted_link_tile : default_to;
            if (active) {
                // With pressure zero or one the integer threshold is zero.
                // A route still requires a surviving local detachment.
                if (available <= 0 || !funded) return;
                // Both the preferred and allowed fallback source must be
                // excluded without pathfinding. A real route miss stays paid.
                const auto excluded = [&](int from) {
                    return from < 0 || link_to < 0 || reach_cache.beyond_march_radius(from, link_to);
                };
                if (excluded(sec->lead_own_tile) && (!calibrated || excluded(sec->land_lead_tile))) return;
            }
            if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) return;
            AbstractTheaterWorld w = reaction.world;
            if (auto* tgt = w.find(sec_id)) {
                if (funded) {
                    if (bayes) {
                        const int front = tgt->link_front();
                        auto& linked = tgt->sim_subfronts[static_cast<std::size_t>(front)];
                        linked.supply_cut = false;
                        linked.state.supply_health = std::min(100, linked.state.supply_health + 22);
                        refresh_sector_bayes(*tgt, front);
                    } else {
                        tgt->supply_cut = false;
                        tgt->supply_health = std::min(100, tgt->supply_health + 22);
                    }
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (alternatives || eval > best.post_counter_eval) {
                const auto actor = resolve_own_actor(*sec, link_to);
                if (actor.eta < 99) consider(CounteractionOutcome{"restore_link", std::move(w), eval, actor.id, actor.tile,
                                            link_to, actor.eta});
            }
        }
    };

    if (reaction.response.kind == "cut_supply") {
        eval_restore_link();
        eval_depth_fallback();
    } else {
        eval_depth_fallback();
        eval_restore_link();
    }

    // Counter 4: Exploit enemy thinning in secondary theater if opponent committed reserves away.
    if (reaction.response.kind == "reinforce_defense") {
        const bool screen = (defs.ai_ablation.operator_trial.reinforcement(country) & 8) != 0;
        const auto push_candidate = [sec_id, calibrated, screen](const AbstractSectorState& other) {
            if (other.player_owned || other.sector == sec_id || other.own_strength <= other.enemy_strength ||
                other.enemy_strength <= 0) return false;
            return !screen || ((other.target_tile >= 0 || other.key_city_tile >= 0) &&
                               (other.lead_own_tile >= 0 || (calibrated && other.land_lead_tile >= 0)));
        };
        // Reaching a candidate still costs a node even if its route fails.
        if (screen && std::none_of(reaction.world.sectors.begin(), reaction.world.sectors.end(), push_candidate))
            return best;
        if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) return best;
        AbstractTheaterWorld w = reaction.world;
        bool exploited = false;
        bool kept = false;
        std::uint64_t push_unit = 0;
        int push_from = -1;
        int push_to = -1;
        int push_eta = 1;
        for (auto& other : w.sectors) {
            if (push_candidate(other)) {
                push_to = other.target_tile >= 0 ? other.target_tile : other.key_city_tile;
                const auto actor = resolve_own_actor(other, push_to);
                push_unit = actor.id;
                push_from = actor.tile;
                push_eta = actor.eta;
                if (push_eta < 99) {
                    if (bayes) {
                        const int opri = std::clamp(other.primary_subfront, 0,
                                                    std::clamp(other.subfront_count, 1, 2) - 1);
                        auto& ossf = other.sim_subfronts[static_cast<std::size_t>(opri)];
                        // The route is the witness for THIS local proposal. A
                        // different site needs its own paid projection. The
                        // same mission changes no resources or elapsed time:
                        // feeding already attrited forces back into the same
                        // forecast would manufacture a different outcome.
                        const auto effect = algorithms::revision(ossf.state.target_tile, push_to,
                                                                 ossf.mission, FrontMission::advance);
                        if (active && effect != algorithms::Revision::changed) {
                            kept = true;
                        } else {
                            ossf.mission = FrontMission::advance;
                            if (active) {
                                // A new local mission has a measured route,
                                // not the previous directive's speed or age.
                                const int count = std::clamp(other.subfront_count, 1, 2);
                                const bool blocked = other.land_own_strength <= 0 && inland_target(board, push_to);
                                update_subfront_bayesian(ossf, count, opening_peer_pressure(other, opri, false),
                                                         std::max(1, push_eta), blocked, false, false);
                                sync_sector_totals_from_subfronts(other);
                            } else {
                                refresh_sector_bayes(other, opri);
                            }
                        }
                    } else {
                        other.target_captured = true;
                    }
                    exploited = true;
                    break;
                }
            }
        }
        if (exploited) {
            // Keep the proposed route, the original charge and the list of
            // choices. Unsupported local gains never replace a paid baseline.
            const int eval = kept ? reaction.post_reaction_eval : evaluate_abstract_world(w, defs, country, nation);
            if (alternatives || eval > best.post_counter_eval) {
                consider(CounteractionOutcome{"counter_push", std::move(w), eval, push_unit, push_from, push_to, push_eta, kept});
            }
        }
    }
    return best;
}


} // namespace ew4::rules::theater_search
