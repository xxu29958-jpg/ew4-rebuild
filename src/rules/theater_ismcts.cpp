#include "rules/theater_forward_model.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/theater_diplomacy.hpp"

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
void finalize_candidate_bindings(const CombatSnapshot &board, const std::map<std::uint64_t, ReserveUnit> &by_id,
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
            const int eta = dir.target >= 0 ? reach_cache.arrival_turns(r.tile, dir.target,
                                                                        board.tiles[r.tile].unit->definition_index)
                                            : 1;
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

    int init_cities = 0;
    int end_cities = 0;
    int init_sup_sum = 0;
    int end_sup_sum = 0;
    int ai_sector_cnt = 0;
    for (const auto &s : binding_counter.world.sectors) {
        if (s.player_owned) continue;
        ++ai_sector_cnt;
        if (s.initial_key_city_held) ++init_cities;
        if (s.key_city_held) ++end_cities;
        if (s.target_captured) ++end_cities;
        init_sup_sum += s.initial_supply_health;
        end_sup_sum += s.supply_health;
    }
    cand.projected_cities_held_delta = end_cities - init_cities;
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
    finalize_candidate_bindings(board, by_id, reach_cache, !ply1.world.legacy_eval, ply1.commander_notes, binding_actor,
                                cand);
    ply1.deepened = true;
}

// Every iteration samples a single common national intent for all of that power's fronts.
AbstractTheaterWorld sample_belief_determinization_impl(const CombatSnapshot &board, const TheaterBeliefState &belief,
                                                        const AbstractTheaterWorld &observed, int iteration) {
    auto world = observed;
    world.sampled = true;
    std::uint64_t rng = belief.info_set_hash + UINT64_C(0x9e3779b97f4a7c15) * iteration;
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

void backpropagate(IsNode &node, int value, std::vector<ReturnSample> &samples) {
    ++node.visits;
    node.sum += value;
    int *link = &node.first_sample;
    while (*link >= 0 && samples[*link].value < value)
        link = &samples[*link].next;
    const int successor = *link;
    *link = static_cast<int>(samples.size());
    samples.push_back({value, successor});
}

int lower_quartile(const IsNode &node, const std::vector<ReturnSample> &samples) {
    // Integrate the empirical quantile over [0, .25], including a fractional boundary observation.
    std::int64_t sum = 0;
    int index = node.first_sample;
    for (int weight = node.visits; weight > 0; weight -= 4) {
        sum += static_cast<std::int64_t>(std::min(4, weight)) * samples[index].value;
        index = samples[index].next;
    }
    return static_cast<int>(sum / node.visits);
}

// All compatible existing children get one availability event, including when expanding a sibling.
template <typename Key>
std::pair<int, int> select_child(std::vector<IsNode> &arena, int parent, int count, Key key, bool maximize) {
    int first_new = -1, choice = -1, selected_node = -1;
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
    return {choice, selected_node};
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
                            std::shared_ptr<const std::vector<int>> land_components) {
    auto &candidates = trace.candidates;
    const auto &nation = board.countries.at(country);
    const auto initial = build_initial_world(board, defs, country, sectors, std::move(land_components));
    const bool single_ply = defs.ai_ablation.ply1_only(country);
    const bool search =
        board.city_industry && !single_ply && !defs.ai_ablation.ismcts_disabled(country) && !initial.legacy_eval;
    std::vector<int> legal;
    std::vector<Ply1ScreenState> screens(candidates.size());
    for (size_t i = 0; i < candidates.size(); ++i) {
        auto &c = candidates[i];
        if (!c.feasible) continue;
        if (trace.nodes_evaluated >= config.max_node_budget) break;
        screens[i] =
            screen_candidate_ply1(board, defs, round, country, visible, initial, reserves, by_id, routes, config, c);
        legal.push_back(static_cast<int>(i));
        ++c.nodes_evaluated;
        ++trace.nodes_evaluated;
    }
    if (legal.empty()) return;
    trace.max_search_depth = 1;
    if (legal.size() == 1 || single_ply || !search) {
        if (!single_ply && legal.size() > 1) {
            for (size_t j = 0; j < legal.size(); ++j) {
                auto branch = config;
                branch.max_node_budget = trace.nodes_evaluated + (config.max_node_budget - trace.nodes_evaluated) /
                                                                     static_cast<int>(legal.size() - j);
                const int i = legal[j], before = trace.nodes_evaluated;
                deepen_candidate_adversarial(board, defs, country, by_id, routes, branch, trace.nodes_evaluated,
                                             screens[i], candidates[i]);
                candidates[i].nodes_evaluated += trace.nodes_evaluated - before;
                candidates[i].root_visits = 1;
            }
        } else {
            for (int i : legal)
                finalize_candidate_bindings(board, by_id, routes, !initial.legacy_eval, screens[i].commander_notes, {},
                                            candidates[i]);
        }
    } else {
        const AbstractTheaterWorld observed = build_observed_world(initial, sectors);
        std::vector<IsNode> arena;
        const int budget = std::min(2048, config.max_node_budget);
        arena.reserve(static_cast<size_t>(budget) + 1);
        arena.emplace_back();
        std::vector<ReturnSample> samples;
        samples.reserve(static_cast<size_t>(2 * budget));
        std::vector<int> roots(candidates.size(), -1);
        std::vector<int> worst_binding(candidates.size(), std::numeric_limits<int>::max());
        std::vector<ReachableActor> actors(candidates.size());
        const int canonical = static_cast<int>(
            std::count_if(legal.begin(), legal.end(), [&](int i) { return static_cast<size_t>(i) < canonical_count; }));
        const int min_canon_visits =
            std::max(config.min_canonical_root_visits, defs.ai_ablation.operator_trial.min_root_visits(country) ? 1 : 0);
        auto transitions = config;
        transitions.max_node_budget = budget;
        int iterations = 0;
        while (trace.nodes_evaluated < budget && iterations < 512) {
            int remaining_canon_visits = 0;
            if (min_canon_visits > 0) {
                for (int i : legal) {
                    if (static_cast<size_t>(i) >= canonical_count) continue;
                    const int v = roots[i] >= 0 ? arena[roots[i]].visits : 0;
                    if (v < min_canon_visits) remaining_canon_visits += (min_canon_visits - v);
                }
            }
            const bool in_min_visit_pass = remaining_canon_visits > 0;
            const int rem_budget = budget - trace.nodes_evaluated;
            if (in_min_visit_pass) {
                const int per_visit_cap = std::max(3, rem_budget / remaining_canon_visits);
                transitions.max_node_budget = std::min(budget, trace.nodes_evaluated + per_visit_cap);
            } else {
                transitions.max_node_budget = budget;
            }
            const bool allow_ply4 = !in_min_visit_pass || (rem_budget >= remaining_canon_visits * 12);

            auto det = sample_belief_determinization(board, belief, observed, iterations);
            const int width = std::min(static_cast<int>(legal.size()),
                                       std::max(1, canonical) + static_cast<int>(std::sqrt(iterations) / 2));
            const auto [action, root] = select_child(arena, 0, width, [&](int j) { return legal[j]; }, true);
            const int i = legal[action];
            auto &c = candidates[i];
            roots[i] = root;
            std::array<int, 4> path{root};
            int depth = 1;
            int eval_cursor = trace.nodes_evaluated + 1; // +1 for Ply-1 forward simulation below
            std::vector<std::string> notes;
            auto [after, base] = simulate_friendly_action_on_world(board, defs, round, country, visible, det, reserves,
                                                                   by_id, routes, config, c, notes);
            int value = base;
            auto reactions = eval_cursor < transitions.max_node_budget
                                 ? enumerate_and_simulate_opponent_reactions(board, defs, country, routes, after, base,
                                                                             nation, transitions, eval_cursor)
                                 : std::vector<SimulatedReaction>{};
            if (!reactions.empty()) {
                const auto [r, child] = select_child(
                    arena, root, static_cast<int>(reactions.size()),
                    [&](int j) { return reaction_key(reactions[j].response); }, false);
                path[depth++] = child;
                auto &rx = reactions[r];
                std::vector<CounteractionOutcome> options;
                simulate_best_friendly_counteraction(board, defs, country, routes, rx, nation, transitions, eval_cursor,
                                                     &options);
                std::stable_sort(options.begin(), options.end(), [](const auto &a, const auto &b) {
                    return a.post_counter_eval > b.post_counter_eval;
                });
                const auto [reply, grandchild] = options.empty()
                                                     ? std::pair{0, -1}
                                                     : select_child(
                                                           arena, child, static_cast<int>(options.size()),
                                                           [&](int j) { return counter_key(options[j]); }, true);
                if (grandchild >= 0) path[depth++] = grandchild;
                const auto &counter = options[reply];
                value = std::min(base, counter.post_counter_eval);
                if (allow_ply4 && config.max_node_budget >= 64 && eval_cursor < transitions.max_node_budget && grandchild >= 0) {
                    auto next = enumerate_and_simulate_opponent_reactions(board, defs, country, routes, counter.world,
                                                                          counter.post_counter_eval, nation,
                                                                          transitions, eval_cursor);
                    if (!next.empty()) {
                        const auto [follow, leaf] = select_child(
                            arena, grandchild, static_cast<int>(next.size()),
                            [&](int j) { return reaction_key(next[j].response); }, false);
                        path[depth++] = leaf;
                        value += (std::min(0, next[follow].post_reaction_eval - counter.post_counter_eval)) / 2;
                    }
                }
                if (value < worst_binding[i]) {
                    worst_binding[i] = value;
                    actors[i] = rx.actor;
                    c.anticipated_counter = rx.response;
                    c.adversary_penalty = std::max(0, base - rx.post_reaction_eval);
                    c.counter_mitigation_bonus =
                        std::clamp(counter.post_counter_eval - rx.post_reaction_eval, 0, c.adversary_penalty);
                    c.counteraction_kind = counter.bound_unit_id ? counter.kind : "no_available_unit";
                    c.counter_unit_id = counter.bound_unit_id;
                    c.counter_from_tile = counter.from_tile;
                    c.counter_to_tile = counter.to_tile;
                    c.counter_eta_rounds = counter.eta_rounds;
                    c.binding_determinization = iterations ? "posterior_" + std::to_string(iterations) : "nominal_map";
                    c.projected_cities_held_delta = 0;
                    int supply = 0, sectors_count = 0;
                    for (const auto &st : counter.world.sectors) {
                        if (st.player_owned) continue;
                        c.projected_cities_held_delta +=
                            st.key_city_held + st.target_captured - st.initial_key_city_held;
                        supply += st.supply_health - st.initial_supply_health;
                        ++sectors_count;
                    }
                    c.projected_supply_delta = supply / std::max(1, sectors_count);
                }
                if (counter.post_counter_eval > rx.post_reaction_eval &&
                    std::find(c.counter_mitigation_sectors.begin(), c.counter_mitigation_sectors.end(),
                              rx.response.target_sector) == c.counter_mitigation_sectors.end())
                    c.counter_mitigation_sectors.push_back(rx.response.target_sector);
            } else if (c.counteraction_kind == "ply1_screened") {
                c.counteraction_kind = "uncontested";
            }
            for (int k = 0; k < depth; ++k) {
                auto &node = arena[path[k]];
                backpropagate(node, value, samples);
            }
            backpropagate(arena.front(), value, samples);
            const int spent = std::max(1, eval_cursor - trace.nodes_evaluated);
            trace.max_search_depth = std::max(trace.max_search_depth, depth);
            trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
            c.nodes_evaluated += spent;
            ++iterations;
            const int min_tail = (min_canon_visits > 0 && remaining_canon_visits > 1) ? 1 : 2;
            if (budget - trace.nodes_evaluated < min_tail) break;
        }
        trace.expanded_nodes = static_cast<int>(arena.size()) - 1;
        trace.determinizations_used = std::max(1, iterations);
        for (int i : legal) {
            auto &c = candidates[i];
            if (roots[i] < 0) continue;
            const auto &root = arena[roots[i]];
            c.root_visits = root.visits;
            c.expected_belief_score = static_cast<int>(root.sum / root.visits);
            c.worst_belief_score = lower_quartile(root, samples);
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
            c.total_score =
                static_cast<int>(std::lround(std::lerp(static_cast<double>(c.expected_belief_score),
                                                       static_cast<double>(c.worst_belief_score), lambda))) -
                c.switch_penalty + std::min(18, voi);
            finalize_candidate_bindings(board, by_id, routes, true, screens[i].commander_notes, actors[i], c);
        }
        if (iterations) std::erase_if(legal, [&](int i) { return roots[i] < 0; });
    }
    trace.chosen_candidate_id = *std::max_element(legal.begin(), legal.end(), [&](int a, int b) {
        return candidates[a].total_score < candidates[b].total_score;
    });
}

} // namespace ew4::rules::theater_search
