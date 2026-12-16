#include "search/adversary.hpp"
#include "algorithms/random.hpp"
#include "rules/theater_forward_internal.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/theater_commitment.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_diplomacy.hpp"
#include "search/bounded_search.hpp"
#include "search/risk.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <set>
#include <tuple>
#include <utility>

namespace ew4::rules::theater_search {
namespace {
int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

// Authoritative game city classification for projected-city telemetry only
// (matches battle_outcome.cpp:22, movement_action.cpp:189, theater_joint_intel.cpp:143,
// theater_joint_tree.cpp:1004-1006, and playthrough.cpp:1656: non-farm construction (`type != 4`) owned by a hostile country).
// Public map state only (never reads hidden unit state); does not alter search scoring or decisions.
bool is_hostile_capturable_city(const CombatSnapshot &board, int country, int tile) noexcept {
    if (tile < 0 || tile >= board.grid.tile_count()) return false;
    const auto &cell = board.tiles[static_cast<std::size_t>(tile)];
    return cell.construction.has_value() && cell.construction->type != 4 && cell.country.has_value() &&
           countries_hostile(board, country, *cell.country);
}

bool sector_projected_city_capture(const CombatSnapshot &board, int country, const AbstractTheaterWorld &world,
                                   const AbstractSectorState &st) noexcept {
    if (!st.target_captured) return false;
    if (world.use_bayesian_eval && !world.legacy_eval) {
        const int n_sf = std::clamp(st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            const auto &ssf = st.sim_subfronts[static_cast<std::size_t>(k)];
            if (ssf.target_captured && is_hostile_capturable_city(board, country, ssf.state.target_tile)) {
                return true;
            }
        }
        return false;
    }
    return is_hostile_capturable_city(board, country, st.target_tile);
}

int compute_projected_cities_held_delta(const CombatSnapshot &board, int country,
                                        const AbstractTheaterWorld &world) noexcept {
    int delta = 0;
    for (const auto &st : world.sectors) {
        if (st.player_owned) continue;
        const int cap = sector_projected_city_capture(board, country, world, st) ? 1 : 0;
        delta += static_cast<int>(st.key_city_held) + cap - static_cast<int>(st.initial_key_city_held);
    }
    return delta;
}
void add_ghost_contact(const CombatSnapshot &board, AbstractTheaterWorld &w, const PropagatedContact &vc, int tile,
                       int strength, bool threaten_nearby_city) {
    if (tile < 0 || tile >= board.grid.tile_count() || strength <= 0) return;
    const bool is_fort = vc.inferred_category == ArmyCategory::fort;
    const bool is_navy_only = vc.inferred_category == ArmyCategory::navy && !vc.transported;
    const bool land_bound = (board.tiles[static_cast<std::size_t>(tile)].terrain_id != 1) && !vc.transported &&
                            vc.inferred_category != ArmyCategory::navy;
    const int tile_comp =
        (land_bound && w.land_components && static_cast<std::size_t>(tile) < w.land_components->size())
            ? (*w.land_components)[static_cast<std::size_t>(tile)]
            : -1;
    const auto same_land_or_unrestricted = [&](int other_tile) noexcept -> bool {
        if (!land_bound || tile_comp < 0 || !w.land_components || other_tile < 0 ||
            static_cast<std::size_t>(other_tile) >= w.land_components->size()) {
            return true;
        }
        const int oc = (*w.land_components)[static_cast<std::size_t>(other_tile)];
        return oc < 0 || oc == tile_comp;
    };

    const int sec_id = site_sector(board, tile);
    auto *st = w.find(sec_id);
    if (!st) {
        // Fall back to the nearest active AI sector within operational reach if contact is on a border tile.
        int best_d = 999;
        for (auto &cand : w.sectors) {
            if (cand.player_owned) continue;
            const int anchor = cand.key_city_tile >= 0 ? cand.key_city_tile : cand.best_attack_target;
            if (anchor < 0) continue;
            if (tile_comp >= 0) {
                bool reachable_comp = same_land_or_unrestricted(anchor);
                for (int k = 0; !reachable_comp && k < std::clamp(cand.subfront_count, 1, 2); ++k) {
                    if (cand.sim_subfronts[static_cast<std::size_t>(k)].state.land_component == tile_comp) {
                        reachable_comp = true;
                    }
                }
                if (!reachable_comp) continue;
            }
            const int d = board.grid.distance(tile, anchor);
            if (d < best_d && d <= 8) {
                best_d = d;
                st = &cand;
            }
        }
    }
    if (!st || st->player_owned) return;
    st->enemy_strength = sat_add_int(st->enemy_strength, strength);
    if (!is_navy_only && !is_fort) st->land_enemy_strength = sat_add_int(st->land_enemy_strength, strength);
    const int sf_idx = resolve_subfront_for_tile(board, w, *st, tile);
    auto &ssf = st->sim_subfronts[static_cast<std::size_t>(sf_idx)];
    const bool subfront_land_reachable =
        !land_bound || tile_comp < 0 || ssf.state.land_component < 0 || ssf.state.land_component == tile_comp;
    if (subfront_land_reachable) {
        ssf.state.enemy_strength = sat_add_int(ssf.state.enemy_strength, strength);
        adjust_arms_for_reserve(ssf.state.enemy_arms, vc.inferred_category, strength);
        ++ssf.state.enemy_arms.unit_count;
        ssf.enemy_hp_sum += strength;
        ssf.enemy_max_hp_sum += std::max(strength, vc.raw_strength);
        finalize_arms_health(ssf.state.enemy_arms, ssf.enemy_hp_sum, ssf.enemy_max_hp_sum);
    }
    if (!is_fort && vc.inferred_movement > 0 && st->visible_enemies.size() < 10) {
        st->visible_enemies.push_back(SectorActor{vc.identity, tile, strength, vc.inferred_movement, is_navy_only, true,
                                                  vc.owner, vc.inferred_category, vc.transported, vc.min_range,
                                                  vc.max_range, subfront_land_reachable ? sf_idx : -2});
    }
    if (threaten_nearby_city && !is_fort && !is_navy_only && st->key_city_tile >= 0 &&
        same_land_or_unrestricted(st->key_city_tile) && board.grid.distance(tile, st->key_city_tile) <= 4) {
        st->city_threatened = true;
    }
    if (threaten_nearby_city && !is_fort && !is_navy_only && ssf.state.key_city_tile >= 0 &&
        same_land_or_unrestricted(ssf.state.key_city_tile) &&
        board.grid.distance(tile, ssf.state.key_city_tile) <= 4) {
        ssf.state.city_threatened = true;
    }
}

struct Ply1ScreenState {
    AbstractTheaterWorld world{};
    int post_action_eval = 0;
    std::vector<std::string> commander_notes{};
    bool screened = false;
    bool deepened = false;
};
void finalize_candidate_bindings(const std::map<std::uint64_t, ReserveUnit> &by_id,
                                 ReachabilityCache &reach_cache, bool calibrated,
                                 const std::vector<std::string> &commander_notes, const ReachableActor &reaction_actor,
                                 JointCandidate &cand) {
    cand.commander_attribution.clear();
    for (std::size_t i = 0; i < commander_notes.size(); ++i) {
        if (i) cand.commander_attribution += ';';
        cand.commander_attribution += commander_notes[i];
    }

    // Sanitize synthetic unobserved-site ghost IDs so forecast loggers never record non-existent unit IDs.
    const bool synthetic_ghost = (cand.anticipated_counter.actor_unit_id & kSyntheticGhostBit) != 0;
    if (synthetic_ghost) {
        cand.anticipated_counter.actor_unit_id = 0;
        cand.anticipated_counter.path.clear();
    }

    std::string bindings;
    for (const auto &dir : cand.directives) {
        for (const auto rid : dir.assigned_reserves) {
            const auto found = by_id.find(rid);
            if (found == by_id.end()) continue;
            const auto &r = found->second;
            const int eta = dir.target >= 0 ? reach_cache.reserve_arrival_turns(r.tile, dir.target) : 1;
            if (!bindings.empty()) bindings += ';';
            bindings += "ply1:s" + std::to_string(dir.sector) + "<-u" + std::to_string(rid) + "(" +
                        std::to_string(r.tile) + "->" + std::to_string(dir.target) + ",eta=" + std::to_string(eta) +
                        ")";
        }
    }
    if (!cand.anticipated_counter.kind.empty()) {
        if (!synthetic_ghost && cand.anticipated_counter.actor_unit_id != 0) {
            if (reaction_actor.is_virtual) {
                cand.anticipated_counter.path =
                    reach_cache
                        .route_virtual(cand.anticipated_counter.from_tile, cand.anticipated_counter.to_tile,
                                       reaction_actor.owner, reaction_actor.category, reaction_actor.movement,
                                       reaction_actor.transported, true, reaction_actor.min_range,
                                       reaction_actor.max_range)
                        .tiles;
            } else {
                (void)calibrated;
                cand.anticipated_counter.path =
                    reach_cache
                        .route_attack(cand.anticipated_counter.from_tile, cand.anticipated_counter.to_tile)
                        .tiles;
            }
        }
        if (!bindings.empty()) bindings += ';';
        bindings += "ply2:" + cand.anticipated_counter.kind + ":foe_u" +
                    std::to_string(cand.anticipated_counter.actor_unit_id) + "(" +
                    std::to_string(cand.anticipated_counter.from_tile) + "->" +
                    std::to_string(cand.anticipated_counter.to_tile) +
                    ",eta=" + std::to_string(cand.anticipated_counter.eta_rounds) + ")";
    }
    if (cand.counter_unit_id != 0) {
        cand.counter_path = reach_cache.route(cand.counter_from_tile, cand.counter_to_tile).tiles;
        if (!bindings.empty()) bindings += ';';
        bindings += "ply3:" + cand.counteraction_kind + ":u" + std::to_string(cand.counter_unit_id) + "(" +
                    std::to_string(cand.counter_from_tile) + "->" + std::to_string(cand.counter_to_tile) +
                    ",eta=" + std::to_string(cand.counter_eta_rounds) + ")";
    }
    cand.execution_bindings = std::move(bindings);
}

Ply1ScreenState screen_candidate_ply1(const CombatSnapshot &board, const CombatDefinitions &defs, int battle_round,
                                      int country, const std::vector<std::uint8_t> &visible,
                                      const AbstractTheaterWorld &base_world,
                                      const std::vector<ReserveUnit> &reserve_pool,
                                      const std::map<std::uint64_t, ReserveUnit> &by_id, ReachabilityCache &reach_cache,
                                      const JointSearchConfig &config, JointCandidate &cand) {
    Ply1ScreenState st;
    if (!cand.feasible) {
        cand.total_score = std::numeric_limits<int>::min() / 2;
        return st;
    }
    const auto &nation = board.countries.at(country);
    cand.doctrine_tag = opening_doctrine_name(nation.opening_doctrine);
    auto [post_action_world, post_action_eval] =
        simulate_friendly_action_on_world(board, defs, battle_round, country, visible, base_world, reserve_pool, by_id,
                                          reach_cache, config, cand.directives, cand.switch_penalty,
                                          st.commander_notes);
    cand.base_score = post_action_eval;
    cand.expected_belief_score = post_action_eval;
    cand.worst_belief_score = post_action_eval;
    cand.binding_determinization = "nominal_map";
    cand.total_score = search::narrow_score(static_cast<std::int64_t>(post_action_eval) - cand.switch_penalty);
    cand.counteraction_kind = "ply1_screened";
    st.world = std::move(post_action_world);
    st.post_action_eval = post_action_eval;
    st.screened = true;
    return st;
}

void deepen_candidate_adversarial(const CombatSnapshot &board, const CombatDefinitions &defs, int country,
                                  const std::map<std::uint64_t, ReserveUnit> &by_id, ReachabilityCache &reach_cache,
                                  const JointSearchConfig &config, int &nodes_evaluated, Ply1ScreenState &ply1,
                                  JointCandidate &cand) {
    if (!cand.feasible || !ply1.screened) {
        if (!cand.feasible) cand.total_score = std::numeric_limits<int>::min() / 2;
        return;
    }
    const auto &nation = board.countries.at(country);
    const auto &post_action_world = ply1.world;
    const int post_action_eval = ply1.post_action_eval;

    CounteractionOutcome binding_counter{"hold_line", post_action_world, post_action_eval};
    std::vector<int> mitigation_sectors;
    const auto selected = search::minimax_reply(config.max_node_budget, nodes_evaluated, binding_counter,
        [&](int cap, int& cursor) {
            auto options = config;
            options.max_node_budget = cap;
            return enumerate_and_simulate_opponent_reactions(board, defs, country, reach_cache, post_action_world,
                                                             post_action_eval, nation, options, cursor);
        },
        [&](const SimulatedReaction& rx, int cap, int& cursor) {
            auto options = config;
            options.max_node_budget = cap;
            return simulate_best_friendly_counteraction(board, defs, country, reach_cache, rx, nation, options, cursor);
        },
        [](const auto& counter) { return counter.post_counter_eval; },
        [&](const auto& rx, const auto& counter) {
            if (counter.post_counter_eval > rx.post_reaction_eval &&
                std::find(mitigation_sectors.begin(), mitigation_sectors.end(), rx.response.target_sector) ==
                    mitigation_sectors.end()) {
                mitigation_sectors.push_back(rx.response.target_sector);
            }
        });
    const auto* binding_reaction = selected ? &*selected : nullptr;

    cand.projected_cities_held_delta =
        compute_projected_cities_held_delta(board, country, binding_counter.world);
    int init_sup_sum = 0;
    int end_sup_sum = 0;
    int ai_sector_cnt = 0;
    for (const auto &s : binding_counter.world.sectors) {
        if (s.player_owned) continue;
        ++ai_sector_cnt;
        init_sup_sum += s.initial_supply_health;
        end_sup_sum += s.supply_health;
    }
    cand.projected_supply_delta = ai_sector_cnt > 0 ? (end_sup_sum - init_sup_sum) / ai_sector_cnt : 0;

    cand.base_score = post_action_eval;
    std::int64_t net_val = post_action_eval;
    ReachableActor binding_actor{};
    if (binding_reaction != nullptr) {
        const auto impact = search::counter_value(post_action_eval, binding_reaction->post_reaction_eval,
                                                   binding_counter.post_counter_eval, !ply1.world.legacy_eval);
        net_val += impact.recovery - impact.pressure;
        cand.adversary_penalty = search::narrow_score(impact.pressure);
        cand.counter_mitigation_bonus = search::narrow_score(impact.recovery);
        cand.anticipated_counter = binding_reaction->response;
        binding_actor = binding_reaction->actor;
        cand.counteraction_kind = binding_counter.bound_unit_id ? binding_counter.kind : "no_available_unit";
        cand.counter_unit_id = binding_counter.bound_unit_id;
        cand.counter_from_tile = binding_counter.from_tile;
        cand.counter_to_tile = binding_counter.to_tile;
        cand.counter_eta_rounds = binding_counter.eta_rounds;
    } else {
        cand.adversary_penalty = 0;
        cand.counter_mitigation_bonus = 0;
        cand.anticipated_counter = OpponentResponse{};
        cand.counteraction_kind = "uncontested";
        cand.counter_unit_id = 0;
        cand.counter_from_tile = -1;
        cand.counter_to_tile = -1;
        cand.counter_eta_rounds = 0;
    }
    cand.expected_belief_score = search::narrow_score(net_val);
    cand.worst_belief_score = cand.expected_belief_score;
    cand.binding_determinization = "nominal_map";
    cand.total_score = search::narrow_score(net_val - cand.switch_penalty);
    cand.counter_mitigation_sectors = std::move(mitigation_sectors);
    finalize_candidate_bindings(by_id, reach_cache, !ply1.world.legacy_eval, ply1.commander_notes, binding_actor,
                                cand);
    ply1.deepened = true;
}

// Every iteration samples a single common national intent for all of that power's fronts.
AbstractTheaterWorld sample_belief_determinization_impl(const CombatSnapshot &board, const TheaterBeliefState &belief,
                                                        const AbstractTheaterWorld &observed, int iteration,
                                                        bool* constant = nullptr) {
    // Record whether any input can vary, including sources that do not
    // happen to produce an actor in the nominal draw.
    bool could_change = false;
    auto world = observed;
    world.sampled = true;
    const bool numbered = CandidateDecision::active(belief.country);
    const auto index = static_cast<std::uint64_t>(iteration);
    algorithms::ScenarioStream scenario{belief.enemy_sample_seed, numbered ? index : 0};
    algorithms::SplitMix64 legacy{belief.info_set_hash + algorithms::splitmix_stride * index};
    auto uniform = [&]() { return numbered ? scenario.uniform() : legacy.uniform(); };
    std::map<int, size_t> national_draw;
    std::set<int> occupied;
    for (const auto &[owner, national] : belief.hostile_strategies) {
        const auto h = algorithms::categorical(national.hypotheses.size(), iteration == 0,
            [&](size_t i) { return national.hypotheses[i].probability; }, uniform);
        national_draw.emplace(owner, h);
    }
    for (const auto &vc : belief.vanished_contacts) {
        if (vc.distribution.empty()) continue;
        could_change = true;
        if (iteration && uniform() >= vc.present_prob_permille / 1000.0) continue;
        int tile = -1;
        algorithms::WeightedReservoir reservoir;
        const auto n = belief.hostile_strategies.find(vc.owner);
        // Reweight the marginal envelope to the conditional allocation and exclude occupied hexes.
        for (const auto &m : vc.distribution) {
            if (occupied.contains(m.tile)) continue;
            double w = m.prob_permille;
            if (n != belief.hostile_strategies.end()) {
                const auto f = n->second.fronts.find(m.sector);
                if (f != n->second.fronts.end())
                    w *= f->second.allocation[national_draw.at(vc.owner)] / f->second.marginal_allocation;
            }
            if (reservoir.offer(w, iteration == 0, uniform)) tile = m.tile;
        }
        if (!iteration && !reservoir.mode_at_least_absence(vc.present_prob_permille, 1000))
            continue;
        if (tile >= 0) {
            occupied.insert(tile);
            add_ghost_contact(board, world, vc, tile, vc.discounted_strength, true);
        }
    }
    for (const auto &[owner, h] : national_draw) {
        for (const auto &[sector, f] : belief.hostile_strategies.at(owner).fronts) {
            auto *st = world.find(sector);
            if (!st || st->player_owned) continue;
            could_change |= !f.unseen_sites.empty() || f.unseen_anchor >= 0;
            const double allocation = f.allocation[h] / f.marginal_allocation;
            const auto place_reserve = [&](int tile, double strength) {
                if (tile < 0 || strength < 1 || occupied.contains(tile)) return;
                PropagatedContact actor;
                actor.identity = kSyntheticGhostBit | static_cast<std::uint64_t>(tile);
                actor.owner = owner;
                const int rounded = static_cast<int>(std::clamp<double>(
                    std::round(strength), 0.0, static_cast<double>(std::numeric_limits<int>::max())));
                add_ghost_contact(board, world, actor, tile, rounded, true);
                occupied.insert(tile);
            };
            bool deployed_mobile = false;
            for (int site : f.unseen_sites) {
                const int prior = epistemic_unobserved_site_threat(board.tiles[site]);
                const double garrison = prior * allocation * (iteration ? 0.65 + 0.7 * uniform() : 1.0);
                const bool concentrate = !deployed_mobile && site == f.unseen_anchor && !occupied.contains(site);
                place_reserve(site, garrison + (concentrate ? f.hidden_strength[h] : 0));
                deployed_mobile |= concentrate;
            }
            if (!deployed_mobile) place_reserve(f.unseen_anchor, f.hidden_strength[h]);
        }
    }
    if (constant) *constant = !could_change;
    return world;
}

int reaction_key(const OpponentResponse &r) {
    const int kind = r.kind == "counterattack"           ? 0
                     : r.kind == "exploit_thinned_flank" ? 1
                     : r.kind == "cut_supply"            ? 2
                     : r.kind == "reinforce_defense"     ? 3
                                                         : 4;
    return 5 * r.target_sector + kind;
}

int counter_key(const CounteractionOutcome &c) {
    if (c.kind == "counter_reinforce") return 1;
    if (c.kind == "depth_fallback") return 2;
    if (c.kind == "restore_link") return 3;
    if (c.kind == "counter_push") return 4;
    return 0;
}

using DirectiveSignature = std::vector<std::tuple<int, FrontMission, int>>;

DirectiveSignature make_directive_signature(const JointCandidate &c) {
    DirectiveSignature sig;
    sig.reserve(c.directives.size());
    for (const auto &d : c.directives) {
        sig.emplace_back(d.sector, d.mission, d.target);
    }
    std::sort(sig.begin(), sig.end());
    return sig;
}

constexpr int screen_close_gap = 25;

// Only the optional close-score seat can move. Keep the mandatory prefix
// fixed and measure every challenger against its last score. This prevents a
// losing extra root from moving the cutoff or displacing a second allocation.
int close_screen_seat(const std::vector<JointCandidate> &candidates, const std::vector<int> &ranked,
                      const std::vector<int> &scores, std::size_t prefix) {
    std::map<DirectiveSignature, int> counts;
    for (std::size_t j = 0; j < prefix; ++j)
        ++counts[make_directive_signature(candidates[static_cast<std::size_t>(ranked[j])])];
    const int cutoff = scores[static_cast<std::size_t>(ranked[prefix - 1])];
    for (std::size_t j = prefix; j < ranked.size(); ++j) {
        const auto i = static_cast<std::size_t>(ranked[j]);
        if (static_cast<std::int64_t>(cutoff) - scores[i] > screen_close_gap) break;
        const auto it = counts.find(make_directive_signature(candidates[i]));
        if (it == counts.end() || it->second < 2) return ranked[j];
    }
    return ranked[prefix];
}

search::RiskAdjustment risk_adjustment(const AbstractTheaterWorld &initial, const JointCandidate &c) {
    int voi = 0, risk = 0, commanders = 0;
    for (const auto &d : c.directives) {
        const auto *st = initial.find(d.sector);
        if (!st) continue;
        if (!d.assigned_reserves.empty() || d.mission == FrontMission::advance)
            voi += (100 - st->intel_confidence) / 10;
        if (st->commander->lead_commander_id >= 0) {
            risk += st->commander->traits.risk_appetite;
            ++commanders;
        }
    }
    constexpr search::TailPreference preference{0.25, 0.045, 0.15, 0.4};
    return {preference.weight(risk, commanders), c.switch_penalty, voi, 18};
}

void update_candidate_binding_snapshot(const CombatSnapshot &board, int country, JointCandidate &c, int base,
                                       const SimulatedReaction &rx, const CounteractionOutcome &counter, int draw_idx,
                                       ReachableActor &actor_out) {
    actor_out = rx.actor;
    c.anticipated_counter = rx.response;
    const auto impact = search::counter_value(base, rx.post_reaction_eval, counter.post_counter_eval, true);
    c.adversary_penalty = search::narrow_score(impact.pressure);
    c.counter_mitigation_bonus = search::narrow_score(impact.recovery);
    c.counteraction_kind = counter.bound_unit_id ? counter.kind : "no_available_unit";
    c.counter_unit_id = counter.bound_unit_id;
    c.counter_from_tile = counter.from_tile;
    c.counter_to_tile = counter.to_tile;
    c.counter_eta_rounds = counter.eta_rounds;
    c.binding_determinization = draw_idx ? "posterior_" + std::to_string(draw_idx) : "nominal_map";
    c.projected_cities_held_delta = compute_projected_cities_held_delta(board, country, counter.world);
    int supply = 0, sectors_count = 0;
    for (const auto &st : counter.world.sectors) {
        if (st.player_owned) continue;
        supply += st.supply_health - st.initial_supply_health;
        ++sectors_count;
    }
    c.projected_supply_delta = supply / std::max(1, sectors_count);
    if (counter.post_counter_eval > rx.post_reaction_eval &&
        std::find(c.counter_mitigation_sectors.begin(), c.counter_mitigation_sectors.end(),
                  rx.response.target_sector) == c.counter_mitigation_sectors.end()) {
        c.counter_mitigation_sectors.push_back(rx.response.target_sector);
    }
}

// All accesses to the live rule model stay on this side of the search interface.
// The scheduler owns the cursor. Transitions report the cost of real simulations.
class TheaterModel {
    const CombatSnapshot& board;
    const CombatDefinitions& defs;
    int round, country;
    const std::vector<std::uint8_t>& visible;
    const TheaterBeliefState& belief;
    const std::vector<SectorData>& sectors;
    const std::vector<ReserveUnit>& reserves;
    const std::map<std::uint64_t, ReserveUnit>& by_id;
    ReachabilityCache& routes;
    const JointSearchConfig& config;
    const AbstractTheaterWorld& initial;
    ResponseFailures failures{routes, country};
    bool fixed_draws = false;
    JointSearchConfig capped(int limit) const {
        auto branch = config;
        branch.max_node_budget = limit;
        return branch;
    }

  public:
    using Key = theater_joint_detail::CommitmentKey;
    using Signature = DirectiveSignature;
    using State = AbstractTheaterWorld;
    using Screen = Ply1ScreenState;
    using Binding = ReachableActor;
    using Response = SimulatedReaction;
    using Counter = CounteractionOutcome;
    using Notes = std::vector<std::string>;

    TheaterModel(const CombatSnapshot& position, const CombatDefinitions& catalog, int turn, int seat,
                 const std::vector<std::uint8_t>& sight, const TheaterBeliefState& intelligence,
                 const std::vector<SectorData>& summaries, const std::vector<ReserveUnit>& pool,
                 const std::map<std::uint64_t, ReserveUnit>& roster, ReachabilityCache& paths,
                 const JointSearchConfig& options, const State& root)
        : board(position), defs(catalog), round(turn), country(seat), visible(sight), belief(intelligence),
          sectors(summaries), reserves(pool), by_id(roster), routes(paths), config(options), initial(root) {}

    // Generated and supplied roots have both passed through validate_candidate_feasibility.
    bool legal(const JointCandidate& c) const { return c.feasible; }
    int common_prefix(const Key& a, const Key& b) const {
        return theater_joint_detail::common_commitment_prefix(a, b);
    }
    Key key(const JointCandidate& c) const { return theater_joint_detail::commitment_signature(c); }
    Signature signature(const JointCandidate& c) const { return make_directive_signature(c); }
    int key(const Response& r) const { return reaction_key(r.response); }
    int key(const Counter& c) const { return counter_key(c); }
    int value(const Response& r) const { return r.post_reaction_eval; }
    int value(const Counter& c) const { return c.post_counter_eval; }
    int close_slot(const std::vector<JointCandidate>& pool, const std::vector<int>& order,
                   const std::vector<int>& scores, std::size_t prefix) const {
        return close_screen_seat(pool, order, scores, prefix);
    }
    State observed() const { return build_observed_world(initial, sectors); }
    State draw(const State& state, int index) {
        return sample_belief_determinization_impl(board, belief, state, index, index == 0 ? &fixed_draws : nullptr);
    }
    bool constant_panel() const {
        // One model per decision. All transitions are deterministic given
        // the sampled world. Repetition changes neither the integer mean
        // nor the lower tail. A tied binding retains its first witness.
        return fixed_draws && CandidateDecision::active(country);
    }
    // All sampled worlds are then identical. An exact empty response
    // remains empty at every larger allowance. A smaller allowance can
    // only reject it, not create an action. Repeated equal returns leave
    // the mean, lower tail, switching cost and canonical tie order fixed.
    // No reply or actor is bound; the screen already owns the notes.
    bool fixed_terminal_tree() const { return constant_panel(); }
    Screen screen(JointCandidate& c) {
        return screen_candidate_ply1(board, defs, round, country, visible, initial, reserves, by_id, routes, config, c);
    }
    void deepen(int limit, int& cursor, Screen& state, JointCandidate& c) {
        deepen_candidate_adversarial(board, defs, country, by_id, routes, capped(limit), cursor, state, c);
    }
    // Response and counter enumeration charge before every new simulation.
    // At zero credit paid reads remain valid, and the first unfunded
    // transition sets the sticky truncation flag, even with no results.
    bool resolves_at_limit() const { return true; }
    auto checkpoint(JointCandidate& c) const {
        // A rejected trial cannot publish changes to the candidate's charge.
        return [&c, penalty = c.switch_penalty] { c.switch_penalty = penalty; };
    }
    bool same_projection(const JointCandidate& a, const JointCandidate& b) const {
        // Screening already fixed each charge and its own execution identity.
        // Share only the ordered inputs to the forward model for this decision.
        return CandidateDecision::active(country) && same_forward_orders(initial, a.directives, b.directives);
    }
    auto play(const State& state, JointCandidate& c, Notes& log, algorithms::OrderedTerms* tape = nullptr) {
        return simulate_friendly_action_on_world(board, defs, round, country, visible, state, reserves,
                                                 by_id, routes, config, c.directives, c.switch_penalty, log, tape);
    }
    // Each path belongs to one projection and sample. Selection failures
    // may survive changes to supply or strength. Completed local effects
    // additionally require an unchanged counter and a disjoint sector.
    struct ReplyPath {
        EnemySelections misses{false};
        int avoided = 0;
        LocalReplies local;
        std::unique_ptr<algorithms::OrderedTerms> projection;
        auto project(TheaterModel& m, const State& state, JointCandidate& c, Notes& notes) {
            if (CandidateDecision::active(m.country) && algorithms::OrderedTerms::ordered &&
                state.sampled && !state.legacy_eval && state.use_bayesian_eval && state.sectors.size() >= 2)
                projection = std::make_unique<algorithms::OrderedTerms>();
            return m.play(state, c, notes, projection.get());
        }
        int avoided_probes() const { return avoided; }
        auto responses(TheaterModel& m, const State& s, int base, int limit, int& cursor, bool* cut,
                       SharedReactions* shared = nullptr) {
            const bool record = CandidateDecision::active(m.country) && local.begin(s);
            return enumerate_and_simulate_opponent_reactions(
                m.board, m.defs, m.country, m.routes, s, base, m.board.countries.at(m.country),
                m.capped(limit), cursor, cut, &misses, nullptr, &m.failures, &avoided, record ? &local : nullptr, shared);
        }
        auto leaves(TheaterModel& m, const State& s, const Response& r, const Counter& c, int limit,
                    int& cursor, bool* cut, search::TerminalCost& cost) {
            const bool reuse = !misses.empty() && same_response_roster(s, c.world);
            auto parts = std::move(local);
            const bool combine = CandidateDecision::active(m.country) && parts.select(s, r, c, cost);
            return enumerate_and_simulate_opponent_reactions(
                m.board, m.defs, m.country, m.routes, c.world, m.value(c), m.board.countries.at(m.country),
                m.capped(limit), cursor, cut, nullptr, reuse ? &misses : nullptr, &m.failures,
                nullptr, combine ? &parts : nullptr);
        }
    };
    // The first contender draw resumes already paid screens. A new
    // finalist draw instead captures the current projection directly.
    struct Round {
        int remaining;
        bool enabled;
        SharedReactions reactions;

        void finish(bool complete) { if (enabled) reactions.finish(complete); }
        int recovered_steps() const { return reactions.recovered_steps(); }

        auto play(TheaterModel& m, const State& state, JointCandidate& c, Notes& notes) {
            auto* tape = enabled ? reactions.prepare(--remaining > 0) : nullptr;
            return m.play(state, c, notes, tape);
        }
        auto responses(ReplyPath& path, TheaterModel& m, const State& s,
                       int base, int limit, int& cursor, bool* cut) {
            if (reactions.deferred()) {
                if (enabled) {
                    auto* tape = reactions.prepare(--remaining > 0);
                    if (tape && path.projection) *tape = std::move(*path.projection);
                }
                path.projection.reset();
            }
            return path.responses(m, s, base, limit, cursor, cut, enabled ? &reactions : nullptr);
        }
    };
    auto contender_round(int width, search::ReuseCost& credits) const {
        return Round{width, width > 1 && CandidateDecision::active(country) && algorithms::OrderedTerms::ordered,
                     SharedReactions{failures, config.reserve_reach_turns, &credits}};
    }
    // Width and the selected response depend on the complete action
    // set. The payment cap is used only to bill or interrupt a query.
    bool tree_payments_only() const { return true; }
    auto tree_round(search::ReuseCost& credits) const {
        return contender_round(2, credits);
    }
    auto final_round(int width) const {
        return Round{width, width > 1 && CandidateDecision::active(country) && algorithms::OrderedTerms::ordered,
                     SharedReactions{failures, config.reserve_reach_turns}};
    }
    auto best(const Response& r, int limit, int& cursor, bool* truncated) {
        return simulate_best_friendly_counteraction(board, defs, country, routes, r, board.countries.at(country),
                                                    capped(limit), cursor, nullptr, truncated);
    }
    auto counters(const Response& r, int limit, int& cursor, bool* cut = nullptr) {
        std::vector<Counter> options;
        simulate_best_friendly_counteraction(board, defs, country, routes, r, board.countries.at(country),
                                            capped(limit), cursor, &options, cut);
        return options;
    }
    void begin(JointCandidate& c) const { c.doctrine_tag = opening_doctrine_name(board.countries.at(country).opening_doctrine); }
    void screened(JointCandidate& c) const { c.counteraction_kind = "ply1_screened"; }
    void uncontested(JointCandidate& c) const {
        if (c.counteraction_kind == "ply1_screened") c.counteraction_kind = "uncontested";
    }
    void bind(JointCandidate& c, int base, const Response& rx, const Counter& counter, int draw_index,
              Binding& actor) const {
        update_candidate_binding_snapshot(board, country, c, base, rx, counter, draw_index, actor);
    }
    void note_reply(JointCandidate& c, const Response& rx, const Counter& counter) const {
        if (counter.post_counter_eval > rx.post_reaction_eval &&
            std::find(c.counter_mitigation_sectors.begin(), c.counter_mitigation_sectors.end(),
                      rx.response.target_sector) == c.counter_mitigation_sectors.end())
            c.counter_mitigation_sectors.push_back(rx.response.target_sector);
    }
    const Notes& notes(const Screen& s) const { return s.commander_notes; }
    void finish(JointCandidate& c, const Notes& log, const Binding& actor, bool calibrated) {
        finalize_candidate_bindings(by_id, routes, calibrated, log, actor, c);
    }
    void finish_screen(JointCandidate& c, const Screen& s) {
        finish(c, s.commander_notes, {}, !initial.legacy_eval);
    }
    auto score(const JointCandidate& c, const std::vector<int>& values) const {
        return search::summarize_risk(values, risk_adjustment(initial, c));
    }
    void rank(JointCandidate& c) const {
        c.total_score = risk_adjustment(initial, c)(c.expected_belief_score, c.worst_belief_score);
    }
};

} // namespace

AbstractTheaterWorld build_observed_world(const AbstractTheaterWorld &initial,
                                          const std::vector<SectorData> &sectors) {
    AbstractTheaterWorld observed = initial;
    for (size_t i = 0; i < sectors.size() && i < observed.sectors.size(); ++i) {
        auto &st = observed.sectors[i];
        st.enemy_strength = sectors[i].observed_enemy_strength;
        for (int k = 0; k < st.subfront_count; ++k) {
            auto &ssf = st.sim_subfronts[k];
            auto &sf = ssf.state;
            sf.enemy_strength = sf.observed_enemy_strength;
            sf.enemy_arms = sf.observed_enemy_arms;
            ssf.enemy_hp_sum = sf.observed_enemy_hp_sum;
            ssf.enemy_max_hp_sum = sf.observed_enemy_max_hp_sum;
        }
    }
    return observed;
}

AbstractTheaterWorld sample_belief_determinization(const CombatSnapshot &board, const TheaterBeliefState &belief,
                                                   const AbstractTheaterWorld &observed, int iteration) {
    return sample_belief_determinization_impl(board, belief, observed, iteration);
}

void search_theater_actions(const CombatSnapshot &board, const CombatDefinitions &defs, int round, int country,
                            const std::vector<std::uint8_t> &visible, const TheaterBeliefState &belief,
                            const std::vector<SectorData> &sectors, const std::vector<ReserveUnit> &reserves,
                            const std::map<std::uint64_t, ReserveUnit> &by_id, ReachabilityCache &routes,
                            const JointSearchConfig &config, size_t canonical_count, JointDecisionTrace &trace,
                            const AbstractTheaterWorld& initial) {
    if (trace.nodes_evaluated >= std::min(2048, config.max_node_budget)) {
        trace.chosen_candidate_id = -1;
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
        return;
    }

    const bool single_ply = defs.ai_ablation.ply1_only(country);
    const bool search =
        board.city_industry && !single_ply && !defs.ai_ablation.ismcts_disabled(country) && !initial.legacy_eval;
    const bool use_staged =
        search && (config.staged_budget_allocator || defs.ai_ablation.operator_trial.staged_alloc(country));
    const auto& trial = defs.ai_ablation.operator_trial;
    ew4::search::Limits limits{
        config.max_node_budget, config.max_adversary_responses, config.max_candidates,
        std::max(config.min_canonical_root_visits, trial.min_root_visits(country) ? 1 : 0),
        screen_close_gap, trial.screen_mode(country), single_ply, search, use_staged,
        config.staged_signature_diversity || trial.staged_sig_div(country)};
    limits.reject_unresolved = CandidateDecision::active(country);
    TheaterModel model(board, defs, round, country, visible, belief, sectors, reserves, by_id, routes, config, initial);
    if (CandidateDecision::active(country)) {
        limits.finish_started = true;
        // Reply caps only restrict fresh charges. Paid evidence is read
        // in place, and all effects belong to one decision.
        limits.extend_final_draws = true;
        limits.share_tree_steps = true;
        search::schedule_portfolio(limits, trace.candidates, [&](std::size_t i, const JointCandidate& root) {
            if (!model.legal(root)) return search::Role::excluded;
            if (root.surge) return search::Role::optional;
            return i < canonical_count || root.from_widening ? search::Role::ordinary : search::Role::external;
        });
    }
    ew4::search::run(model, limits, canonical_count, trace);
}

} // namespace ew4::rules::theater_search
