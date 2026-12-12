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

// Exact same unchanged risk-adjusted scoring formula as lines 673-690 (zero weight changes).
RiskScoreSummary compute_unchanged_risk_score(const AbstractTheaterWorld &initial, const JointCandidate &c,
                                              const std::vector<int> &vals) {
    RiskScoreSummary out;
    if (vals.empty()) return out;
    std::int64_t sum = 0;
    for (int v : vals) sum += v;
    out.expected_val = static_cast<int>(sum / static_cast<std::int64_t>(vals.size()));
    out.worst_val = lower_quartile_vec(vals);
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
    out.total_score =
        static_cast<int>(std::lround(std::lerp(static_cast<double>(out.expected_val),
                                               static_cast<double>(out.worst_val), lambda))) -
        c.switch_penalty + std::min(18, voi);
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

void run_staged_halving_search(const CombatSnapshot &board, const CombatDefinitions &defs, int round, int country,
                               const std::vector<std::uint8_t> &visible, const TheaterBeliefState &belief,
                               const std::vector<SectorData> &sectors, const std::vector<ReserveUnit> &reserves,
                               const std::map<std::uint64_t, ReserveUnit> &by_id, ReachabilityCache &routes,
                               const JointSearchConfig &config, const AbstractTheaterWorld &initial,
                               const std::vector<int> &feasible_legal, JointDecisionTrace &trace) {
    auto &candidates = trace.candidates;
    const auto &nation = board.countries.at(country);
    const AbstractTheaterWorld observed = build_observed_world(initial, sectors);
    const int limit = std::min(2048, config.max_node_budget);
    const int N = static_cast<int>(feasible_legal.size());
    const bool use_sig_div =
        config.staged_signature_diversity || defs.ai_ablation.operator_trial.staged_sig_div(country);
    const int mode = use_sig_div ? 0 : defs.ai_ablation.operator_trial.screen_mode(country);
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
    std::vector<CanonicalCandidateKey> canon_keys(candidates.size());
    for (int i : feasible_legal) canon_keys[static_cast<std::size_t>(i)] = make_canonical_key(candidates[static_cast<std::size_t>(i)]);
    std::vector<int> ordered = feasible_legal;
    std::sort(ordered.begin(), ordered.end(), [&](int a, int b) {
        return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
    });

    // Common Random Numbers (CRN) determinization pool shared identically across all contenders on each draw_idx.
    std::vector<AbstractTheaterWorld> dets;
    auto get_det = [&](int draw_idx) -> const AbstractTheaterWorld & {
        while (static_cast<int>(dets.size()) <= draw_idx) {
            dets.push_back(sample_belief_determinization(board, belief, observed, static_cast<int>(dets.size())));
        }
        return dets[static_cast<std::size_t>(draw_idx)];
    };

    struct DrawCacheEntry {
        bool has_ply1 = false;
        bool has_ply3 = false;
        AbstractTheaterWorld after{};
        int base = 0;
        bool has_rx = false;
        SimulatedReaction worst_rx{};
        CounteractionOutcome best_counter{};
        int ply3_val = 0;
        int ply3_replies = 0;
    };

    struct CandTrack {
        std::vector<std::string> notes{};
        ReachableActor best_actor{};
        int worst_binding_val = std::numeric_limits<int>::max();
        int total_visits = 0;
        int total_replies = 0;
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

    auto pick_worst_rx = [](const std::vector<SimulatedReaction> &rxs) -> const SimulatedReaction * {
        if (rxs.empty()) return nullptr;
        const SimulatedReaction *best = &rxs[0];
        for (std::size_t k = 1; k < rxs.size(); ++k) {
            if (rxs[k].post_reaction_eval < best->post_reaction_eval ||
                (rxs[k].post_reaction_eval == best->post_reaction_eval &&
                 reaction_key(rxs[k].response) < reaction_key(best->response))) {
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
        c.doctrine_tag = opening_doctrine_name(nation.opening_doctrine);
        if (trace.nodes_evaluated >= budget) {
            continue;
        }
        int cursor = trace.nodes_evaluated + 1; // +1 for Ply-1 on det_0
        auto [after, base] = simulate_friendly_action_on_world(board, defs, round, country, visible, det0, reserves,
                                                               by_id, routes, config, c, tk.notes);
        tk.s1_ply1_ok = true;
        tk.s1_base = base;
        tk.s1_val = base;
        c.base_score = base;
        c.counteraction_kind = "ply1_screened";
        auto &ce = tk.cache[0];
        ce.has_ply1 = true;
        ce.after = std::move(after);
        ce.base = base;

        const int spent = std::max(1, cursor - trace.nodes_evaluated);
        trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
        c.nodes_evaluated += spent;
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
        const auto sc = compute_unchanged_risk_score(initial, candidates[static_cast<std::size_t>(i)], {val});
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
    int k1 = (width <= limit / 20)
                 ? static_cast<int>(s1_pool.size())
                 : std::min(static_cast<int>(s1_pool.size()), std::clamp((ranked_width + 1) / 2, 3, 5));
    const int mandatory = k1;
    if (k1 < static_cast<int>(s1_pool.size()) && k1 < 6 &&
        (static_cast<std::int64_t>(s1_scores[static_cast<std::size_t>(s1_pool[static_cast<std::size_t>(k1 - 1)])]) -
         s1_scores[static_cast<std::size_t>(s1_pool[static_cast<std::size_t>(k1)])]) <= screen_close_gap &&
        (budget - trace.nodes_evaluated) >= (k1 + 1) * 11) {
        ++k1;
    }
    const int rem_after_s1 = budget - trace.nodes_evaluated;
    if (rem_after_s1 < k1 * 6) {
        k1 = std::min(k1, rem_after_s1 / 6);
    }
    std::vector<int> s2_pool;
    if (k1 >= 2) {
        if (use_sig_div && k1 < static_cast<int>(s1_pool.size())) {
            s2_pool.reserve(static_cast<std::size_t>(k1));
            std::set<DirectiveSignature> seen_sigs;
            std::vector<int> deferred;
            deferred.reserve(s1_pool.size());
            for (int idx : s1_pool) {
                const auto sig = make_directive_signature(candidates[static_cast<std::size_t>(idx)]);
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
            s2_pool.assign(s1_pool.begin(), s1_pool.begin() + k1);
            if (mode == 2 && k1 > mandatory)
                s2_pool.back() = close_screen_seat(candidates, s1_pool, s1_scores, static_cast<std::size_t>(mandatory));
        }
        std::sort(s2_pool.begin(), s2_pool.end(), [&](int a, int b) {
            return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
        });
    }

    // -------------------------------------------------------------------------
    // Stage 2: Deepen S2 contenders on shared Ply-3 (reply_cap = 4) over det_0 [, det_1].
    // -------------------------------------------------------------------------
    const int s2_before = trace.nodes_evaluated;
    const int full_rc = config.max_adversary_responses;
    int stage2_draws = 0;

    auto run_ply3_draw_for_pool = [&](const std::vector<int> &pool, int draw_idx) -> bool {
        const auto &det = get_det(draw_idx);
        std::vector<int> trial_vals(pool.size(), 0);
        std::vector<int> trial_replies(pool.size(), 0);
        bool all_ok = true;
        for (std::size_t idx = 0; idx < pool.size(); ++idx) {
            const int i = pool[idx];
            auto &c = candidates[static_cast<std::size_t>(i)];
            auto &tk = track[static_cast<std::size_t>(i)];
            auto &ce = tk.cache[draw_idx];
            int cursor = trace.nodes_evaluated;
            bool trunc = false;

            if (!ce.has_ply1) {
                if (cursor >= budget) {
                    trunc = true;
                } else {
                    ++cursor;
                    std::vector<std::string> dummy_notes;
                    auto [after, base] = simulate_friendly_action_on_world(board, defs, round, country, visible, det,
                                                                           reserves, by_id, routes, config, c, dummy_notes);
                    ce.has_ply1 = true;
                    ce.after = std::move(after);
                    ce.base = base;
                }
            }
            int val = ce.base;
            int rep_cnt = 0;
            if (!trunc) {
                auto rx_cfg = config;
                rx_cfg.max_node_budget = budget;
                rx_cfg.max_adversary_responses = full_rc;
                auto rxs = cursor < budget ? enumerate_and_simulate_opponent_reactions(
                                                 board, defs, country, routes, ce.after, ce.base, nation, rx_cfg, cursor, &trunc)
                                           : (trunc = true, std::vector<SimulatedReaction>{});
                rep_cnt = static_cast<int>(rxs.size());
                tk.total_replies += rep_cnt;
                if (!trunc) {
                    if (const auto *wrx = pick_worst_rx(rxs)) {
                        auto c_cfg = config;
                        c_cfg.max_node_budget = budget;
                        CounteractionOutcome best_c = simulate_best_friendly_counteraction(
                            board, defs, country, routes, *wrx, nation, c_cfg, cursor, nullptr, &trunc);
                        if (!trunc) {
                            val = std::min(ce.base, best_c.post_counter_eval);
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
            const int spent = cursor - trace.nodes_evaluated;
            if (spent > 0) {
                trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
                c.nodes_evaluated += spent;
            }
            if (trunc) {
                all_ok = false;
                break;
            }
            ++tk.total_visits;
            trial_vals[idx] = val;
            trial_replies[idx] = rep_cnt;
        }
        if (all_ok) {
            for (std::size_t idx = 0; idx < pool.size(); ++idx) {
                const int i = pool[idx];
                auto &c = candidates[static_cast<std::size_t>(i)];
                auto &tk = track[static_cast<std::size_t>(i)];
                tk.s2_vals.push_back(trial_vals[idx]);
                tk.s2_replies += trial_replies[idx];
                const auto &ce = tk.cache[draw_idx];
                if (ce.has_rx && trial_vals[idx] < tk.worst_binding_val) {
                    tk.worst_binding_val = trial_vals[idx];
                    update_candidate_binding_snapshot(board, country, c, ce.base, ce.worst_rx, ce.best_counter,
                                                      draw_idx, tk.best_actor);
                } else if (!ce.has_rx && c.counteraction_kind == "ply1_screened") {
                    c.counteraction_kind = "uncontested";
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
            if ((budget - trace.nodes_evaluated) >= static_cast<int>(s2_pool.size()) * 10 + 40) {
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
                compute_unchanged_risk_score(initial, candidates[static_cast<std::size_t>(i)], track[static_cast<std::size_t>(i)].s2_vals);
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
        int k2 = std::min<int>(2, static_cast<int>(s2_pool.size()));
        // Widen to 3 finalists ONLY if #3 is close (<= 20 pts) AND remaining budget can still
        // afford >= 2 complete shared Ply-4 draws (det_0 upgrade + fresh det_1) for all 3 finalists,
        // avoiding a collapse to single-draw variance (risk_support = 1).
        if (s2_pool.size() >= 3 &&
            (s2_scores[static_cast<std::size_t>(s2_pool[1])] - s2_scores[static_cast<std::size_t>(s2_pool[2])]) <= 20 &&
            (budget - trace.nodes_evaluated) >= 3 * std::max(18, stage2_draws * 5 + 13)) {
            k2 = 3;
        }
        finalists.assign(s2_pool.begin(), s2_pool.begin() + k2);
        std::sort(finalists.begin(), finalists.end(), [&](int a, int b) {
            return canon_keys[static_cast<std::size_t>(a)] < canon_keys[static_cast<std::size_t>(b)];
        });

        auto run_ply4_draw_for_finalists = [&](int draw_idx) -> bool {
            const auto &det = get_det(draw_idx);
            std::vector<int> trial_vals(finalists.size(), 0);
            std::vector<int> trial_replies(finalists.size(), 0);
            bool all_ok = true;
            for (std::size_t idx = 0; idx < finalists.size(); ++idx) {
                const int i = finalists[idx];
                auto &c = candidates[static_cast<std::size_t>(i)];
                auto &tk = track[static_cast<std::size_t>(i)];
                auto &ce = tk.cache[draw_idx];
                int cursor = trace.nodes_evaluated;
                bool trunc = false;

                if (!ce.has_ply3) {
                    if (!ce.has_ply1) {
                        if (cursor >= budget) {
                            trunc = true;
                        } else {
                            ++cursor;
                            std::vector<std::string> dummy_notes;
                            auto [after, base] = simulate_friendly_action_on_world(
                                board, defs, round, country, visible, det, reserves, by_id, routes, config, c, dummy_notes);
                            ce.has_ply1 = true;
                            ce.after = std::move(after);
                            ce.base = base;
                        }
                    }
                    if (!trunc) {
                        auto rx_cfg = config;
                        rx_cfg.max_node_budget = budget;
                        rx_cfg.max_adversary_responses = full_rc;
                        auto rxs = cursor < budget ? enumerate_and_simulate_opponent_reactions(
                                                         board, defs, country, routes, ce.after, ce.base, nation, rx_cfg,
                                                         cursor, &trunc)
                                                   : (trunc = true, std::vector<SimulatedReaction>{});
                        const int rc2 = static_cast<int>(rxs.size());
                        tk.total_replies += rc2;
                        if (!trunc) {
                            if (const auto *wrx = pick_worst_rx(rxs)) {
                                auto c_cfg = config;
                                c_cfg.max_node_budget = budget;
                                CounteractionOutcome best_c = simulate_best_friendly_counteraction(
                                    board, defs, country, routes, *wrx, nation, c_cfg, cursor, nullptr, &trunc);
                                if (!trunc) {
                                    ce.has_ply3 = true;
                                    ce.has_rx = true;
                                    ce.worst_rx = *wrx;
                                    ce.best_counter = std::move(best_c);
                                    ce.ply3_val = std::min(ce.base, ce.best_counter.post_counter_eval);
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
                if (!trunc && ce.has_rx) {
                    auto f_cfg = config;
                    f_cfg.max_node_budget = budget;
                    f_cfg.max_adversary_responses = full_rc;
                    auto next = cursor < budget ? enumerate_and_simulate_opponent_reactions(
                                                      board, defs, country, routes, ce.best_counter.world,
                                                      ce.best_counter.post_counter_eval, nation, f_cfg, cursor, &trunc)
                                                : (trunc = true, std::vector<SimulatedReaction>{});
                    rep_tot += static_cast<int>(next.size());
                    tk.total_replies += static_cast<int>(next.size());
                    if (!trunc) {
                        if (const auto *wf = pick_worst_rx(next)) {
                            val += std::min(0, wf->post_reaction_eval - ce.best_counter.post_counter_eval) / 2;
                        }
                    }
                }

                const int spent = cursor - trace.nodes_evaluated;
                if (spent > 0) {
                    trace.nodes_evaluated = std::min(budget, trace.nodes_evaluated + spent);
                    c.nodes_evaluated += spent;
                }
                if (trunc) {
                    all_ok = false;
                    break;
                }
                ++tk.total_visits;
                trial_vals[idx] = val;
                trial_replies[idx] = rep_tot;
            }
            if (all_ok) {
                for (std::size_t idx = 0; idx < finalists.size(); ++idx) {
                    const int i = finalists[idx];
                    auto &c = candidates[static_cast<std::size_t>(i)];
                    auto &tk = track[static_cast<std::size_t>(i)];
                    tk.s3_vals.push_back(trial_vals[idx]);
                    tk.s3_replies += trial_replies[idx];
                    const auto &ce = tk.cache[draw_idx];
                    if (ce.has_rx && trial_vals[idx] < tk.worst_binding_val) {
                        tk.worst_binding_val = trial_vals[idx];
                        update_candidate_binding_snapshot(board, country, c, ce.base, ce.worst_rx, ce.best_counter,
                                                      draw_idx, tk.best_actor);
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
            while (upgraded_all_s2 && next_draw < 64 &&
                   (budget - trace.nodes_evaluated) >= static_cast<int>(finalists.size()) * 9) {
                if (!run_ply4_draw_for_finalists(next_draw)) break;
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
            const auto sc = compute_unchanged_risk_score(initial, c, tk.s3_vals);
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
            const auto sc = compute_unchanged_risk_score(initial, c, tk.s2_vals);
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
            const auto sc = compute_unchanged_risk_score(initial, c, {val});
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
        finalize_candidate_bindings(board, by_id, routes, true, tk.notes, tk.best_actor, c);
    }

    // Select winner STRICTLY from the shared adjudication panel `adj_pool` (zero apples-to-oranges comparisons).
    trace.chosen_candidate_id = *std::max_element(adj_pool.begin(), adj_pool.end(), [&](int a, int b) {
        const auto &ca = candidates[static_cast<std::size_t>(a)];
        const auto &cb = candidates[static_cast<std::size_t>(b)];
        if (ca.total_score != cb.total_score) return ca.total_score < cb.total_score;
        if (ca.base_score != cb.base_score) return ca.base_score < cb.base_score;
        return canon_keys[static_cast<std::size_t>(a)] > canon_keys[static_cast<std::size_t>(b)];
    });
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
    if (trace.nodes_evaluated >= std::min(2048, config.max_node_budget)) {
        trace.chosen_candidate_id = -1;
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
        return;
    }
    auto &candidates = trace.candidates;
    const auto &nation = board.countries.at(country);
    const auto initial = build_initial_world(board, defs, country, sectors, std::move(land_components));
    const bool single_ply = defs.ai_ablation.ply1_only(country);
    const bool search =
        board.city_industry && !single_ply && !defs.ai_ablation.ismcts_disabled(country) && !initial.legacy_eval;
    const bool use_staged =
        search && (config.staged_budget_allocator || defs.ai_ablation.operator_trial.staged_alloc(country));

    if (use_staged) {
        std::vector<int> feasible_legal;
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].feasible) feasible_legal.push_back(static_cast<int>(i));
        }
        if (feasible_legal.empty()) return;
        if (feasible_legal.size() > 1) {
            run_staged_halving_search(board, defs, round, country, visible, belief, sectors, reserves, by_id, routes,
                                      config, initial, feasible_legal, trace);
            return;
        }
    }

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
        trace.adjudication_mode = "single_or_non_ismcts";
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
                finalize_candidate_bindings(board, by_id, routes, !initial.legacy_eval, screens[i].commander_notes, {},
                                            candidates[i]);
            }
        }
    } else {
        trace.adjudication_mode = "ismcts_ucb";
        trace.screen_nodes_spent = trace.nodes_evaluated;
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
        std::vector<int> cand_replies(candidates.size(), 0);
        std::vector<int> cand_max_ply(candidates.size(), 1);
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
            cand_replies[i] += static_cast<int>(reactions.size());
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
                    cand_replies[i] += static_cast<int>(next.size());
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
                    c.projected_cities_held_delta = compute_projected_cities_held_delta(board, country, counter.world);
                    int supply = 0, sectors_count = 0;
                    for (const auto &st : counter.world.sectors) {
                        if (st.player_owned) continue;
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
            cand_max_ply[i] = std::max(cand_max_ply[i], depth);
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
        trace.final_nodes_spent = trace.nodes_evaluated - trace.screen_nodes_spent;
        int visited_roots = 0;
        for (int i : legal) {
            auto &c = candidates[i];
            if (roots[i] < 0) {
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
        trace.adjudication_finalists = visited_roots;
        trace.adjudication_panel_horizon = trace.max_search_depth;
        trace.adjudication_panel_reply_cap = config.max_adversary_responses;
        if (iterations) std::erase_if(legal, [&](int i) { return roots[i] < 0; });
    }
    trace.chosen_candidate_id = *std::max_element(legal.begin(), legal.end(), [&](int a, int b) {
        return candidates[a].total_score < candidates[b].total_score;
    });
}

} // namespace ew4::rules::theater_search
