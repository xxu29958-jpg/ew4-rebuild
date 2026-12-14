#include "rules/theater_forward_model.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_diplomacy.hpp"
#include "search/bounded_search.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <tuple>
#include <utility>

namespace ew4::rules::theater_search {
namespace {
int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

std::uint64_t splitmix64_next(std::uint64_t &state) {
    std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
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
                                                  vc.max_range});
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
                                          reach_cache, config, cand, st.commander_notes);
    cand.base_score = post_action_eval;
    cand.expected_belief_score = post_action_eval;
    cand.worst_belief_score = post_action_eval;
    cand.binding_determinization = "nominal_map";
    cand.total_score = post_action_eval - cand.switch_penalty;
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

    // Ply 2: Enumerate and simulate opponent responses on the mutated post-action world.
    auto opponent_budget = config;
    const int remaining = config.max_node_budget - nodes_evaluated;
    opponent_budget.max_node_budget = nodes_evaluated + (remaining + 1) / 2;
    auto reactions =
        enumerate_and_simulate_opponent_reactions(board, defs, country, reach_cache, post_action_world,
                                                  post_action_eval, nation, opponent_budget, nodes_evaluated);

    // Ply 3: For each opponent reaction branch, simulate best legal friendly counteraction and take minimax outcome.
    int worst_final_eval = std::numeric_limits<int>::max();
    const SimulatedReaction *binding_reaction = nullptr;
    CounteractionOutcome binding_counter{"hold_line", post_action_world, post_action_eval};
    std::vector<int> mitigation_sectors;

    int remaining_reactions = static_cast<int>(reactions.size());
    for (const auto &rx : reactions) {
        auto counter_budget = config;
        const int available = config.max_node_budget - nodes_evaluated;
        counter_budget.max_node_budget = nodes_evaluated + available / remaining_reactions;
        --remaining_reactions;
        const auto counter = simulate_best_friendly_counteraction(board, defs, country, reach_cache, rx, nation,
                                                                  counter_budget, nodes_evaluated);
        if (counter.post_counter_eval > rx.post_reaction_eval &&
            std::find(mitigation_sectors.begin(), mitigation_sectors.end(), rx.response.target_sector) ==
                mitigation_sectors.end()) {
            mitigation_sectors.push_back(rx.response.target_sector);
        }
        if (binding_reaction == nullptr || counter.post_counter_eval < worst_final_eval) {
            worst_final_eval = counter.post_counter_eval;
            binding_reaction = &rx;
            binding_counter = counter;
        }
    }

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
    ReachableActor binding_actor{};
    if (binding_reaction != nullptr) {
        cand.adversary_penalty = std::max(0, post_action_eval - binding_reaction->post_reaction_eval);
        const int raw_mitigation =
            std::max(0, binding_counter.post_counter_eval - binding_reaction->post_reaction_eval);
        cand.counter_mitigation_bonus =
            ply1.world.legacy_eval ? raw_mitigation : std::min(cand.adversary_penalty, raw_mitigation);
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
    const int net_val = cand.base_score - cand.adversary_penalty + cand.counter_mitigation_bonus;
    cand.expected_belief_score = net_val;
    cand.worst_belief_score = net_val;
    cand.binding_determinization = "nominal_map";
    cand.total_score = net_val - cand.switch_penalty;
    cand.counter_mitigation_sectors = std::move(mitigation_sectors);
    finalize_candidate_bindings(by_id, reach_cache, !ply1.world.legacy_eval, ply1.commander_notes, binding_actor,
                                cand);
    ply1.deepened = true;
}

// Every iteration samples a single common national intent for all of that power's fronts.
AbstractTheaterWorld sample_belief_determinization_impl(const CombatSnapshot &board, const TheaterBeliefState &belief,
                                                        const AbstractTheaterWorld &observed, int iteration) {
    auto world = observed;
    world.sampled = true;
    const auto seed = CandidateDecision::active(belief.country) ? belief.enemy_sample_seed : belief.info_set_hash;
    std::uint64_t rng = seed + UINT64_C(0x9e3779b97f4a7c15) * iteration;
    auto uniform = [&]() { return static_cast<double>(splitmix64_next(rng) >> 11) * 0x1p-53; };
    std::map<int, size_t> national_draw;
    std::set<int> occupied;
    for (const auto &[owner, national] : belief.hostile_strategies) {
        size_t h = 0;
        if (iteration == 0) {
            for (size_t i = 1; i < national.hypotheses.size(); ++i)
                if (national.hypotheses[i].probability > national.hypotheses[h].probability) h = i;
        } else {
            double u = uniform();
            while (h + 1 < national.hypotheses.size() && (u -= national.hypotheses[h].probability) >= 0)
                ++h;
        }
        national_draw.emplace(owner, h);
    }
    for (const auto &vc : belief.vanished_contacts) {
        if (vc.distribution.empty()) continue;
        if (iteration && uniform() >= vc.present_prob_permille / 1000.0) continue;
        int tile = -1;
        double best = -1, total = 0;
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
            total += w;
            if (iteration ? uniform() * total < w : w > best) {
                tile = m.tile;
                best = w;
            }
        }
        if (!iteration && (total <= 0 || best / total * vc.present_prob_permille < 1000 - vc.present_prob_permille))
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

using SurgeKey = std::tuple<bool, int, int, int, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t>;
using DirectiveKey = std::tuple<int, FrontMission, int, int, int, int, int, int, int, int,
                                std::vector<std::uint64_t>, std::map<std::uint64_t, int>>;
using CanonicalCandidateKey = std::pair<std::vector<DirectiveKey>, SurgeKey>;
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

CanonicalCandidateKey make_canonical_key(const JointCandidate &c) {
    std::vector<DirectiveKey> dkeys;
    dkeys.reserve(c.directives.size());
    for (const auto &d : c.directives) {
        dkeys.emplace_back(d.sector, d.mission, d.target, d.priority, d.budget_floor.money, d.budget_floor.industry,
                           d.budget_floor.food, d.committed_round, d.reviewed_round, d.lead_commander_id,
                           d.assigned_reserves, d.reserve_departures);
    }
    std::sort(dkeys.begin(), dkeys.end());
    SurgeKey skey = c.surge
                        ? SurgeKey{true, c.surge->sector, c.surge->target, c.surge->approach, c.surge->defender,
                                   c.surge->vanguard, c.surge->reserve, c.surge->prep}
                        : SurgeKey{false, -1, -1, -1, 0, 0, 0, 0};
    return {std::move(dkeys), std::move(skey)};
}

int lower_quartile_vec(std::vector<int> vals) {
    if (vals.empty()) return 0;
    std::sort(vals.begin(), vals.end());
    const int n = static_cast<int>(vals.size());
    std::int64_t sum = 0;
    int idx = 0;
    for (int weight = n; weight > 0; weight -= 4) {
        sum += static_cast<std::int64_t>(std::min(4, weight)) * vals[static_cast<std::size_t>(idx++)];
    }
    return static_cast<int>(sum / n);
}

struct RiskScoreSummary {
    int expected_val = 0;
    int worst_val = 0;
    int total_score = 0;
};


int adjusted_score(const AbstractTheaterWorld &initial, const JointCandidate &c, int expected, int worst) {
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
    const double lambda = std::clamp(0.25 - 0.045 * risk / std::max(1, commanders), 0.15, 0.4);
    return
        static_cast<int>(std::lround(std::lerp(static_cast<double>(expected),
                                               static_cast<double>(worst), lambda))) -
        c.switch_penalty + std::min(18, voi);
}

RiskScoreSummary compute_unchanged_risk_score(const AbstractTheaterWorld &initial, const JointCandidate &c,
                                              const std::vector<int> &vals) {
    RiskScoreSummary out;
    if (vals.empty()) return out;
    std::int64_t sum = 0;
    for (int v : vals) sum += v;
    out.expected_val = static_cast<int>(sum / static_cast<std::int64_t>(vals.size()));
    out.worst_val = lower_quartile_vec(vals);
    out.total_score = adjusted_score(initial, c, out.expected_val, out.worst_val);
    return out;
}

void update_candidate_binding_snapshot(const CombatSnapshot &board, int country, JointCandidate &c, int base,
                                       const SimulatedReaction &rx, const CounteractionOutcome &counter, int draw_idx,
                                       ReachableActor &actor_out) {
    actor_out = rx.actor;
    c.anticipated_counter = rx.response;
    c.adversary_penalty = std::max(0, base - rx.post_reaction_eval);
    c.counter_mitigation_bonus =
        std::clamp(counter.post_counter_eval - rx.post_reaction_eval, 0, c.adversary_penalty);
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
    JointSearchConfig capped(int limit) const {
        auto branch = config;
        branch.max_node_budget = limit;
        return branch;
    }

  public:
    using Key = CanonicalCandidateKey;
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
    Key key(const JointCandidate& c) const { return make_canonical_key(c); }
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
    State draw(const State& state, int index) const {
        return sample_belief_determinization(board, belief, state, index);
    }
    Screen screen(JointCandidate& c) {
        return screen_candidate_ply1(board, defs, round, country, visible, initial, reserves, by_id, routes, config, c);
    }
    void deepen(int limit, int& cursor, Screen& state, JointCandidate& c) {
        deepen_candidate_adversarial(board, defs, country, by_id, routes, capped(limit), cursor, state, c);
    }
    auto play(const State& state, JointCandidate& c, Notes& log) {
        return simulate_friendly_action_on_world(board, defs, round, country, visible, state, reserves,
                                                 by_id, routes, config, c, log);
    }
    auto responses(const State& state, int base, int limit, int& cursor, bool* truncated) {
        return enumerate_and_simulate_opponent_reactions(board, defs, country, routes, state, base,
                                                          board.countries.at(country), capped(limit), cursor, truncated);
    }
    auto follow(const Counter& c, int limit, int& cursor, bool* truncated) {
        return responses(c.world, value(c), limit, cursor, truncated);
    }
    auto best(const Response& r, int limit, int& cursor, bool* truncated) {
        return simulate_best_friendly_counteraction(board, defs, country, routes, r, board.countries.at(country),
                                                    capped(limit), cursor, nullptr, truncated);
    }
    auto counters(const Response& r, int limit, int& cursor) {
        std::vector<Counter> options;
        simulate_best_friendly_counteraction(board, defs, country, routes, r, board.countries.at(country),
                                            capped(limit), cursor, &options);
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
        return compute_unchanged_risk_score(initial, c, values);
    }
    void rank(JointCandidate& c) const {
        c.total_score = adjusted_score(initial, c, c.expected_belief_score, c.worst_belief_score);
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
    TheaterModel model(board, defs, round, country, visible, belief, sectors, reserves, by_id, routes, config, initial);
    if (CandidateDecision::active(country)) {
        // Widened ordinary roots need the same initial work as the canonical
        // prefix. The optional operation cannot switch the scheduler itself.
        limits.stable_roots = search;
        int ordinary_width = 0, extra = -1, extras = 0;
        for (std::size_t i = 0; i < trace.candidates.size(); ++i) {
            const auto& root = trace.candidates[i];
            if (!model.legal(root)) continue;
            if (root.surge) {
                extra = static_cast<int>(i);
                ++extras;
            } else if (i < canonical_count || root.from_widening) {
                // Unmarked external probes beyond the prefix cannot change
                // the allocator used to compare the original portfolio.
                ++ordinary_width;
            }
        }
        ew4::search::schedule_crowded_pool(limits, ordinary_width);
        // The generator appends at most one probe. External multi-probe
        // portfolios have no unique extra role and keep the joint ranking.
        if (extras == 1 && limits.staged && limits.screen_mode == 1 && !limits.diverse)
            limits.probe_index = extra;
    }
    ew4::search::run(model, limits, canonical_count, trace);
}

} // namespace ew4::rules::theater_search
