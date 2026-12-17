#include "algorithms/forecast.hpp"
#include "algorithms/allocation.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_forward_internal.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/theater_diplomacy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

namespace ew4::rules::theater_search {

void sync_sector_totals_from_subfronts(AbstractSectorState& st) noexcept {
    int own_sum = 0;
    int foe_sum = 0;
    int sup_sum = 0;
    bool any_city_held = false;
    bool any_target_cap = false;
    bool any_sup_cut = false;
    const int n = std::clamp(st.subfront_count, 1, 2);
    for (int k = 0; k < n; ++k) {
        const auto& ssf = st.sim_subfronts[static_cast<std::size_t>(k)];
        own_sum = sat_add_int(own_sum, ssf.state.own_strength);
        foe_sum = sat_add_int(foe_sum, ssf.state.enemy_strength);
        sup_sum += ssf.state.supply_health;
        if (ssf.key_city_held) any_city_held = true;
        if (ssf.target_captured) any_target_cap = true;
        if (ssf.supply_cut) any_sup_cut = true;
    }
    st.own_strength = own_sum;
    st.enemy_strength = foe_sum;
    st.supply_health = sup_sum / n;
    const auto& pri = st.sim_subfronts[static_cast<std::size_t>(std::clamp(st.primary_subfront, 0, n - 1))];
    st.key_city_held = (pri.state.key_city_tile >= 0) ? pri.key_city_held : any_city_held;
    st.target_captured = pri.target_captured || any_target_cap;
    st.supply_cut = any_sup_cut;
    st.advance_momentum = static_cast<int>(std::lround(pri.advance_momentum_f));
}

void update_subfront_bayesian(SimSubFront& ssf, int subfront_count, int secondary_enemy_pressure, int march_turns,
                              bool pure_naval_vs_land, bool stalled_same_target, bool apply_attrition) noexcept {
    const auto fv = build_subfront_combat_features(
        ssf.state, ssf.mission, ssf.commander_attack_mod, ssf.commander_defense_mod, march_turns, ssf.supply_cut,
        ssf.isolated_units, subfront_count, secondary_enemy_pressure, ssf.target_unobserved_prior);
    const auto pred = default_calibrated_combat_model().predict_subfront(fv);
    ssf.predictive_sigma = pred.predictive_sigma;

    constexpr algorithms::RetentionPolicy hold_policy{
        0.99f, 0.55f, 0.44f, 0.02f, 0.98f, 0.08f, 0.04f, 0.35f, 0.65f, 0.08f, 0.50f};
    constexpr algorithms::ProgressPolicy capture_policy{
        0.15f, 0.35f, 0.98f, 0.50f, 2, 0.22f, 16.0f, 0.25f, 0.35f};

    auto& state = ssf.state;
    const auto available = std::int64_t{state.own_strength} + state.allied_strength / 2;
    const bool advancing = ssf.mission == FrontMission::advance;
    const auto ratio = [&](double lower, double upper) {
        return algorithms::normalized_ratio(static_cast<double>(available) + 30.0,
                                             static_cast<double>(state.enemy_strength) + 30.0, lower, upper);
    };
    const float pressure = state.city_threatened && state.enemy_strength > available ? ratio(0.25, 1.0) : 1.0f;
    const auto retention = algorithms::retention(hold_policy, pred.p_front_hold, state.key_city_tile >= 0,
        state.city_threatened, state.enemy_strength > 0, state.own_strength > 0 || state.allied_strength > 0,
        advancing, ssf.mission == FrontMission::defend, pressure);
    ssf.p_front_hold = retention.probability;
    ssf.key_city_held = retention.retained;

    algorithms::ProgressForecast capture{};
    if (advancing && state.target_tile >= 0 && available >= 30) {
        const float force_ratio = state.enemy_strength > 0 ? ratio(0.20f, 1.25f) : 1.0f;
        capture = algorithms::forecast_progress(capture_policy, pred.p_siege_capture, march_turns,
            state.attack_target_value, pure_naval_vs_land, stalled_same_target, pressure, force_ratio);
    }
    ssf.p_siege_capture = capture.probability;
    ssf.target_captured = capture.achieved;
    ssf.advance_momentum_f = capture.momentum;

    if (apply_attrition) {
        float own = 1.0f, foe = 1.0f;
        if (state.enemy_strength <= 0 && ssf.target_unobserved_prior <= 0) {
            own = 0.12f;
            foe = 0.0f;
        } else if (ssf.mission == FrontMission::regroup) {
            own = 0.35f;
            foe = 0.25f;
        } else if (ssf.mission == FrontMission::restore_supply) {
            own = 0.45f;
            foe = 0.35f;
        }
        state.own_strength = algorithms::remaining_after_loss(state.own_strength, pred.friendly_attrition_mean, 0.85f, own);
        state.enemy_strength = algorithms::remaining_after_loss(state.enemy_strength, pred.enemy_attrition_mean, 0.85f, foe);
    }
}

int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatDefinitions& defs, int country,
                            const CombatCountrySnapshot& nation, algorithms::OrderedTerms* terms) {
    OpeningDoctrine active_doctrine = nation.opening_doctrine;
    if (const auto ov = defs.ai_ablation.seat_style_overrides.find(country);
        ov != defs.ai_ablation.seat_style_overrides.end() && ov->second.forced_doctrine.has_value()) {
        active_doctrine = *ov->second.forced_doctrine;
    }
    const DoctrineWeightProfile resolved = resolve_doctrine_profile(defs, nation, country);
    const DoctrineWeightProfile base_prof = default_doctrine_profile(active_doctrine);
    const int d_off = resolved.offense_tempo - base_prof.offense_tempo;
    const int d_def = resolved.depth_defense - base_prof.depth_defense;
    const int d_siege = resolved.siege_concentration - base_prof.siege_concentration;
    const int d_amph = resolved.amphibious_projection - base_prof.amphibious_projection;
    const int d_coal = resolved.coalition_aid_priority - base_prof.coalition_aid_priority;
    const int d_econ = resolved.economic_development - base_prof.economic_development;
    const int d_res = resolved.reserve_retention - base_prof.reserve_retention;
    const int d_flank = resolved.flank_maneuver - base_prof.flank_maneuver;
    const bool has_custom_style =
        (d_off | d_def | d_siege | d_amph | d_coal | d_econ | d_res | d_flank) != 0;

    if (world.use_bayesian_eval && !world.legacy_eval) {
        algorithms::OrderedTerms::Sum score_d(world.command_coordination, terms, world.sectors.size());
        for (const auto& s : world.sectors) {
            if (s.player_owned) continue;
            score_d.begin(s.sector);
            const int n_sf = std::clamp(s.subfront_count, 1, 2);
            const double lambda_risk_local =
                (s.commander && s.commander->lead_commander_id >= 0)
                    ? std::clamp(0.18 - 0.03 * static_cast<double>(s.commander->traits.risk_appetite), 0.10, 0.28)
                    : 0.18;

            for (int k = 0; k < n_sf; ++k) {
                const auto& ssf = s.sim_subfronts[static_cast<std::size_t>(k)];
                const auto& sf = ssf.state;

                // 1. V_hold: Smooth expected key-city survival value (invariant hold_gain so Ply-2 never rewards threats!).
                if (sf.key_city_tile >= 0) {
                    const double hold_gain = 40.0 + static_cast<double>(sf.key_city_value);
                    const double loss_pen = 80.0 + static_cast<double>(sf.key_city_value);
                    score_d += algorithms::binary_value(ssf.p_front_hold, hold_gain, loss_pen);
                }

                // 2. V_cap: Smooth expected objective capture + momentum value.
                if (ssf.mission == FrontMission::advance && sf.target_tile >= 0) {
                    const double face = 52.0 + static_cast<double>(sf.attack_target_value);
                    const double credit = static_cast<double>(ssf.p_siege_capture) * face;
                    // Distinct fronts retain their own progress. The site
                    // itself cannot change hands twice at the same endpoint.
                    if (ssf.single_transfer) score_d.add_claim(sf.target_tile, face, credit, ssf.advance_momentum_f);
                    else score_d += credit + ssf.advance_momentum_f;
                }
                const std::int64_t eff_own_sf =
                    static_cast<std::int64_t>(sf.own_strength) + sf.allied_strength / 2;
                if (!sf.city_threatened && sf.suggested_mission == FrontMission::advance &&
                    eff_own_sf >= sf.enemy_strength &&
                    (ssf.mission == FrontMission::defend || ssf.mission == FrontMission::regroup)) {
                    score_d -= 18.0;
                }

                // 3. V_force: Smooth log-ratio combat balance + calibrated net casualty exchange (own + foe attrition).
                constexpr algorithms::RelativeValue relative{30.0, 36.0, 1.15, 14.0, 40.0, 22.0, 18.0,
                                                              0.85, 0.5, 6.0, 55.0};
                relative.accumulate(score_d, sf.own_strength, 0.5 * static_cast<double>(sf.allied_strength),
                                    sf.enemy_strength, ssf.initial_own_strength, ssf.initial_enemy_strength);

                // 4. V_sup: Supply continuity & isolation avoidance.
                score_d += static_cast<double>(sf.supply_health) / 3.0;
                if (ssf.supply_cut) score_d -= 45.0;

                // 5. Posterior predictive epistemic risk penalty (-lambda_risk * stakes * sigma).
                const double stakes =
                    std::min(160.0, (sf.key_city_tile >= 0 ? static_cast<double>(sf.key_city_value) : 20.0) +
                                        (ssf.mission == FrontMission::advance ? static_cast<double>(sf.attack_target_value)
                                                                              : 0.0));
                score_d.add_product(-(lambda_risk_local * stakes), static_cast<double>(ssf.predictive_sigma));
            }

            if (s.approaching_strength > 0) {
                const std::int64_t cover =
                    std::max<std::int64_t>(0, static_cast<std::int64_t>(s.initial_own_strength) - s.home_thinned_amount) +
                    s.relief_strength;
                const double exposed =
                    static_cast<double>(std::max<std::int64_t>(0, static_cast<std::int64_t>(s.approaching_strength) - cover)) /
                    static_cast<double>(s.approaching_strength);
                const int stakes = s.approach_site.tile >= 0 ? s.approach_site.value : s.key_city_value;
                score_d.add_product(-exposed, 80.0 + stakes);
            }
            if (s.home_thinned_amount > 0 && s.enemy_strength > 0 && s.own_strength < s.enemy_strength) {
                score_d -= std::min(48.0, static_cast<double>(s.home_thinned_amount) / 5.0);
            }
            score_d += std::min(12.0, static_cast<double>(s.uncommitted_reserve_strength) / 28.0);
            if (s.mission == FrontMission::advance && world.player_advance_pressure > 0 && s.committed_in_strength > 0) {
                score_d += std::min(24.0, static_cast<double>(world.player_advance_pressure) / 2.0);
            }

            // Smooth doctrine & style preferences anchored on primary sub-front probabilities.
            const auto& pri_ssf = s.sim_subfronts[static_cast<std::size_t>(std::clamp(s.primary_subfront, 0, n_sf - 1))];
            const double p_cap = static_cast<double>(pri_ssf.p_siege_capture);
            const double p_hold = static_cast<double>(pri_ssf.p_front_hold);
            if (s.sector == nation.strategic_bias_sector && s.mission == FrontMission::advance) score_d += 12.0;
            switch (active_doctrine) {
            case OpeningDoctrine::balanced: break;
            case OpeningDoctrine::continental_push:
                if (s.mission == FrontMission::advance) score_d += 10.0 + 8.0 * p_cap;
                else if (s.mission == FrontMission::defend) score_d -= 4.0;
                break;
            case OpeningDoctrine::defensive_depth:
                if (s.mission == FrontMission::defend) score_d += 6.0 + 8.0 * p_hold;
                else if (s.mission == FrontMission::regroup) score_d += 8.0;
                break;
            case OpeningDoctrine::maritime_flank:
                if (s.has_naval_force && (s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                    score_d += 14.0 + 8.0 * p_cap;
                }
                break;
            case OpeningDoctrine::coalition_support:
                if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) score_d += 10.0;
                if (!s.supply_cut) score_d += 8.0;
                break;
            }
            if (has_custom_style) {
                if (s.mission == FrontMission::advance) {
                    score_d += static_cast<double>(d_off) * (12.0 + 10.0 * p_cap) / 100.0;
                    if (s.committed_in_strength > 0) score_d += static_cast<double>(d_siege) * 12.0 / 100.0;
                    if (s.sector == nation.strategic_bias_sector || s.committed_in_strength > 0) {
                        score_d += static_cast<double>(d_flank) * 10.0 / 100.0;
                    }
                } else if (s.mission == FrontMission::defend) {
                    score_d += static_cast<double>(d_def) * (8.0 + 10.0 * p_hold) / 100.0;
                } else if (s.mission == FrontMission::regroup) {
                    score_d += static_cast<double>(d_def * 10 + d_econ * 10) / 100.0;
                }
                if (s.has_naval_force && (s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                    score_d += static_cast<double>(d_amph) * (14.0 + 8.0 * p_cap) / 100.0;
                }
                if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) {
                    score_d += static_cast<double>(d_coal) * 12.0 / 100.0;
                }
                if (!s.supply_cut) {
                    score_d += static_cast<double>(d_econ) * 8.0 / 100.0;
                }
                score_d += static_cast<double>(d_res) * std::min(16.0, static_cast<double>(s.uncommitted_reserve_strength) / 20.0) / 100.0;
            }
        }
        return static_cast<int>(std::lround(score_d.finish()));
    }

    int score = world.command_coordination;
    for (const auto& s : world.sectors) {
        if (s.player_owned) continue;
        // Material & territorial survival value from mutated forward world state (legacy Lanchester path).
        if (s.key_city_tile >= 0) {
            if (s.key_city_held) {
                score += (s.city_threatened ? 60 : 28) + s.key_city_value;
            } else {
                score -= 75 + s.key_city_value;
            }
        }
        if (s.target_captured) {
            score += 48 + s.attack_target_value;
        }
        score += s.advance_momentum;
        if (!s.city_threatened && s.suggested_mission == FrontMission::advance &&
            (s.mission == FrontMission::defend || s.mission == FrontMission::regroup)) {
            // Surrendering offensive initiative in an unthreatened active theater concedes the ground.
            score -= 28;
        }
        // Combat power ratio in contested theater after movements/strikes.
        if (s.enemy_strength > 0) {
            const std::int64_t eff_own = static_cast<std::int64_t>(s.own_strength) + s.allied_strength / 2;
            const std::int64_t foe_s = s.enemy_strength;
            if (eff_own * 2 >= foe_s * 5) score += 36;
            else if (eff_own * 2 >= foe_s * 3) score += 18;
            else if (eff_own * 5 >= foe_s * 2) score += 6;
            else score -= 36;
            score += static_cast<int>(std::clamp<std::int64_t>((eff_own - foe_s) / 14, -40, 40));
        } else {
            score += std::min(22, s.own_strength / 18);
        }
        // Supply continuity and operational reserve readiness.
        score += s.supply_health / 3;
        if (s.supply_cut) score -= 45;
        if (s.home_thinned_amount > 0 && s.enemy_strength > 0 && s.own_strength < s.enemy_strength) {
            score -= std::min(48, s.home_thinned_amount / 5);
        }
        score += std::min(12, s.uncommitted_reserve_strength / 28);
        if (s.mission == FrontMission::advance && world.player_advance_pressure > 0 && s.committed_in_strength > 0) {
            score += std::min(24, world.player_advance_pressure / 2);
        }

        // Opening doctrine preferences evaluate against concrete projected action differentials
        // (ensuring bounded-floor StrategyRandom choices survive dynamic scoring without overriding capital survival
        // or drowning out commander-synergy tipping points).
        if (s.sector == nation.strategic_bias_sector && s.mission == FrontMission::advance) score += 10;
        switch (active_doctrine) {
        case OpeningDoctrine::balanced: break;
        case OpeningDoctrine::continental_push:
            if (s.mission == FrontMission::advance) score += (s.target_captured ? 18 : 10);
            else if (s.mission == FrontMission::defend) score -= 4;
            break;
        case OpeningDoctrine::defensive_depth:
            if (s.mission == FrontMission::defend) score += (s.key_city_held ? 14 : 6);
            else if (s.mission == FrontMission::regroup) score += 8;
            break;
        case OpeningDoctrine::maritime_flank:
            if (s.has_naval_force && (world.legacy_eval || s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                score += 14 + (s.target_captured ? 8 : 0);
            }
            break;
        case OpeningDoctrine::coalition_support:
            if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) score += 10;
            if (!s.supply_cut) score += 8;
            break;
        }
        if (has_custom_style) {
            if (s.mission == FrontMission::advance) {
                score += (d_off * (s.target_captured ? 22 : 12)) / 100;
                if (s.committed_in_strength > 0) score += (d_siege * 12) / 100;
                if (s.sector == nation.strategic_bias_sector || s.committed_in_strength > 0) {
                    score += (d_flank * 10) / 100;
                }
            } else if (s.mission == FrontMission::defend) {
                score += (d_def * (s.key_city_held ? 18 : 8)) / 100;
            } else if (s.mission == FrontMission::regroup) {
                score += (d_def * 10 + d_econ * 10) / 100;
            }
            if (s.has_naval_force && (s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                score += (d_amph * (s.target_captured ? 22 : 14)) / 100;
            }
            if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) {
                score += (d_coal * 12) / 100;
            }
            if (!s.supply_cut) {
                score += (d_econ * 8) / 100;
            }
            score += (d_res * std::min(16, s.uncommitted_reserve_strength / 20)) / 100;
        }
    }
    return score;
}

int resolve_subfront_for_tile(const CombatSnapshot& board, const AbstractTheaterWorld& world,
                              const AbstractSectorState& st, int tile) noexcept {
    if (st.subfront_count <= 1 || tile < 0 || tile >= board.grid.tile_count()) return 0;
    const auto& sf0 = st.sim_subfronts[0].state;
    const auto& sf1 = st.sim_subfronts[1].state;
    if (world.land_components && static_cast<std::size_t>(tile) < world.land_components->size() &&
        board.tiles[static_cast<std::size_t>(tile)].terrain_id != 1) {
        const int c = (*world.land_components)[static_cast<std::size_t>(tile)];
        if (c >= 0) {
            const bool m0 = (sf0.land_component == c);
            const bool m1 = (sf1.land_component == c);
            if (m0 && !m1) return 0;
            if (m1 && !m0) return 1;
        }
    }
    const int a0 = sf0.anchor_tile;
    const int a1 = sf1.anchor_tile;
    if (a0 >= 0 && a1 >= 0 && board.grid.distance(tile, a1) < board.grid.distance(tile, a0)) {
        return 1;
    }
    return 0;
}

// Same event as the siege label in the outcome harvest. Settlement
// geography and ownership are public. Never inspect an occupant here.
static bool single_transfer(const CombatSnapshot& board, int country, int target) {
    if (target < 0 || target >= board.grid.tile_count()) return false;
    const auto& t = board.tiles[target];
    return t.construction && t.construction->type != 4 && t.country && countries_hostile(board, country, *t.country);
}

AbstractTheaterWorld build_initial_world(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                         const std::vector<SectorData>& active_sectors,
                                         std::shared_ptr<const std::vector<int>> land_components) {
    AbstractTheaterWorld world;
    world.land_components = std::move(land_components);
    world.legacy_eval = defs.ai_ablation.legacy_eval(country);
    world.use_bayesian_eval = !world.legacy_eval && !defs.ai_ablation.lanchester_uncalibrated(country);
    bool needs_land_comp = false;
    for (const auto& s : active_sectors) {
        const int n_sf = std::clamp(s.summary.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            if (s.summary.subfronts[static_cast<std::size_t>(k)].land_component >= 0) {
                needs_land_comp = true;
                break;
            }
        }
        if (needs_land_comp) break;
    }
    if (!world.land_components && needs_land_comp) {
        world.land_components = std::make_shared<const std::vector<int>>(compute_dry_land_components(board));
    }
    for (const auto& s : active_sectors) {
        if (s.summary.player_owned) {
            world.player_advance_pressure += s.summary.player_advance_pressure;
        }
        AbstractSectorState st;
        st.sector = s.summary.sector;
        st.commander = &s.commander;
        // Both lists can legitimately be empty when the two represented
        // landmasses contain sites but all formations are elsewhere.
        if (world.use_bayesian_eval && (defs.ai_ablation.operator_trial.reinforcement(country) & 48)) {
            st.own_fronts = &s.subfront_own_unit_ids;
        }
        st.coalition = s.coalition;
        st.own_strength = s.summary.own_strength;
        st.land_own_strength = s.land_own_strength;
        st.initial_own_strength = s.summary.own_strength;
        st.approaching_strength = s.approaching_strength;
        if (CandidateDecision::active(country) && !s.summary.player_owned) {
            st.approach_site = s.approach_site;
            st.interrupted_link_front = s.interrupted_link_front;
        }
        st.pre_reaction_own_strength = s.summary.own_strength;
        st.enemy_strength = s.summary.enemy_threat;
        st.land_enemy_strength = s.land_enemy_strength;
        st.allied_strength = s.allied_sector_strength;
        st.supply_health = s.summary.supply_health;
        st.initial_supply_health = s.summary.supply_health;
        st.intel_confidence = s.summary.intel_confidence;
        st.key_city_tile = s.summary.key_city;
        st.key_city_value = s.summary.key_city >= 0 ? site_importance(board.tiles[s.summary.key_city]) : 0;
        if (board.dynamic_battlefield && s.summary.key_city >= 0 && board.tiles[s.summary.key_city].construction) {
            const int dur = board.tiles[s.summary.key_city].construction->durability;
            st.key_city_defense_permille = dur < 30 ? 0 : (dur < 70 ? 650 : 1000);
        }
        st.defend_value = s.defend_value;
        st.attack_target_value = s.attack_value > 0 ? s.attack_value : 20;
        st.best_attack_target = s.best_attack_target;
        st.best_target_distance = s.best_target_distance;
        st.target_unobserved_prior = s.target_unobserved_prior;
        st.depth_fallback_value = s.depth_fallback_value;
        st.depth_fallback_tile =
            world.use_bayesian_eval
                ? s.depth_fallback_tile
                : (s.depth_fallback_tile >= 0 ? s.depth_fallback_tile : s.summary.key_city);
        st.interrupted_link_tile = s.interrupted_link_tile;
        st.local_roster = {s.local_roster};
        st.bind_leaders(s.leaders);
        st.lead_enemy_unit_id = s.lead_enemy_unit_id;
        st.lead_enemy_tile = s.lead_enemy_tile;
        st.lead_enemy_strength = s.lead_enemy_strength;
        st.lead_enemy_movement = s.lead_enemy_movement;
        st.visible_enemies = s.visible_enemies;
        if (world.use_bayesian_eval && (defs.ai_ablation.operator_trial.reinforcement(country) & 4)) {
            // The SCSA seed which assigned a visible force need not be its final anchor.
            const auto credited_front = [&](std::uint64_t id) {
                for (int k = 0; k < std::clamp(s.summary.subfront_count, 1, 2); ++k) {
                    const auto& credits = s.subfront_visible_enemy_ids[static_cast<std::size_t>(k)];
                    if (std::any_of(credits.begin(), credits.end(), [id](auto entry) { return entry.first == id; }))
                        return k;
                }
                return -2;
            };
            st.lead_enemy_front = credited_front(st.lead_enemy_unit_id);
            for (auto& actor : st.visible_enemies)
                if (!actor.is_virtual) actor.accounted_front = credited_front(actor.id);
        }
        st.suggested_mission = s.summary.suggested_mission;
        st.player_owned = s.summary.player_owned;
        st.has_naval_force = s.has_naval_force;
        st.key_city_held = st.key_city_tile >= 0;
        st.city_threatened = s.best_defend_city >= 0;
        st.home_threat_at_order = st.city_threatened ? st.enemy_strength : 0;
        st.local_funds = {s.summary.local_funds.money, s.summary.local_funds.industry};
        st.initial_key_city_held = st.key_city_held;
        st.supply_cut = s.has_interrupted_link;
        st.national_shortage = s.national_shortage;

        st.subfront_count = std::clamp(s.summary.subfront_count, 1, 2);
        st.primary_subfront = std::clamp(s.summary.primary_subfront, 0, st.subfront_count - 1);
        for (int k = 0; k < st.subfront_count; ++k) {
            auto& ssf = st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.state = s.summary.subfronts[static_cast<std::size_t>(k)];
            ssf.initial_own_strength = ssf.state.own_strength;
            ssf.initial_enemy_strength = ssf.state.enemy_strength;
            ssf.pre_reaction_own_strength = ssf.state.own_strength;
            ssf.initial_supply_health = ssf.state.supply_health;
            ssf.isolated_units = s.subfront_isolated_units[static_cast<std::size_t>(k)];
            ssf.target_unobserved_prior = s.subfront_target_unobserved_prior[static_cast<std::size_t>(k)];
            ssf.enemy_hp_sum = ssf.state.observed_enemy_hp_sum;
            ssf.enemy_max_hp_sum = ssf.state.observed_enemy_max_hp_sum;
            ssf.mission = ssf.state.suggested_mission;
            ssf.single_transfer = CandidateDecision::active(country) &&
                                  single_transfer(board, country, ssf.state.target_tile);
            ssf.supply_cut = s.has_interrupted_link && (k == st.link_front());
            ssf.key_city_held = ssf.state.key_city_tile >= 0;
            ssf.p_front_hold = ssf.key_city_held ? 0.90f : 0.0f;
            if (ssf.state.attack_target_value <= 0) ssf.state.attack_target_value = 20;
        }
        world.sectors.push_back(std::move(st));
    }
    return world;
}

namespace {

// Only the effects used by this projection. Eligibility, departure history,
// original funding requests and priority stay with each executable order.
struct ForwardOrder {
    int sector;
    FrontMission mission;
    int target;
    const std::vector<std::uint64_t>& assigned_reserves;
    int support;
    int recognition;

    bool operator==(const ForwardOrder& b) const {
        return sector == b.sector && mission == b.mission && target == b.target &&
               assigned_reserves == b.assigned_reserves && support == b.support && recognition == b.recognition;
    }
};

// The local balance and commander are fixed for the decision, including
// every sampled world. Transfer and recipient checks still run on that world.
ForwardOrder project_order(const TheaterDirective& request, const AbstractSectorState& sector, bool active) {
    std::array<int, 2> funds{request.budget_floor.money, request.budget_floor.industry};
    if (active) funds = algorithms::covered_request<2>(funds, sector.local_funds);
    const int support = std::min(28, funds[0] / 6 + funds[1] / 2);
    const auto* officer = sector.commander;
    const int merit = officer && officer->lead_commander_id >= 0 ? officer->merit_recognition : 0;
    const int recognition = merit / (request.priority >= 60 || !request.assigned_reserves.empty() ? 2 : 4);
    return {request.sector, request.mission, request.target, request.assigned_reserves, support, recognition};
}

} // namespace

bool same_forward_orders(const AbstractTheaterWorld& initial, std::span<const TheaterDirective> a,
                         std::span<const TheaterDirective> b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const auto& x, const auto& y) {
        if (x.sector != y.sector) return false;
        const auto* sector = initial.find(x.sector);
        if (!sector || sector->player_owned) return x == y;
        return project_order(x, *sector, true) == project_order(y, *sector, true);
    });
}

std::pair<AbstractTheaterWorld, int> simulate_friendly_action_on_world(
    const CombatSnapshot& board, const CombatDefinitions& defs, int battle_round, int country,
    const std::vector<std::uint8_t>& visible, const AbstractTheaterWorld& base_world,
    const std::vector<ReserveUnit>& reserve_pool, const std::map<std::uint64_t, ReserveUnit>& by_id,
    ReachabilityCache& reach_cache, const JointSearchConfig& config, const std::vector<TheaterDirective>& directives,
    int& switch_penalty,
    std::vector<std::string>& commander_notes, algorithms::OrderedTerms* tape) {
    const auto& nation = board.countries.at(country);
    const bool calibrated = !defs.ai_ablation.legacy_eval(country);
    AbstractTheaterWorld world = base_world;
    for (auto& sec_st : world.sectors) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.initial_enemy_strength = ssf.state.enemy_strength;
        }
    }
    std::map<std::uint64_t, int> committed; // Single assigned sector per validated formation.

    const bool track_source = world.use_bayesian_eval && (defs.ai_ablation.operator_trial.reinforcement(country) & 16);

    const bool active = CandidateDecision::active(country);
    // A readiness estimate can improve a forecast but cannot carry out
    // an action when the last capable formation has departed.
    const bool separate_capacity = active && track_source;
    const auto apply_support = [separate_capacity](AbstractSectorState& sector, AbstractSubFront& line, int boost) {
        sector.own_strength = sat_add_int(sector.own_strength, boost);
        line.own_strength = sat_add_int(line.own_strength, boost);
        if (!separate_capacity && (sector.land_own_strength > 0 || !sector.has_naval_force))
            sector.land_own_strength = sat_add_int(sector.land_own_strength, boost);
    };

    // 1. Apply explicit cross-theater and intratheater reserve movements with ETA attenuation and home debit.
    //    Under SCSA, directives and incoming reserves route strictly to `primary_subfront` (no teleportation!).
    for (const auto& request : directives) {
        auto* dst = world.find(request.sector);
        if (!dst) continue;
        const auto dir = project_order(request, *dst, active);
        dst->mission = dir.mission;
        dst->target_tile = dir.target;
        const int pri_idx = std::clamp(dst->primary_subfront, 0, std::clamp(dst->subfront_count, 1, 2) - 1);
        auto& pri_ssf = dst->sim_subfronts[static_cast<std::size_t>(pri_idx)];
        pri_ssf.mission = dir.mission;
        const bool has_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        if (has_target && dir.mission == FrontMission::advance) {
            // A site's unobserved garrison is evidence about that destination
            // only. The sector and primary subfront may have different first
            // choices. Bind both to the directive before forecasting responses.
            if (world.use_bayesian_eval && CandidateDecision::active(country)) {
                const int prior = is_tile_directly_visible(board, visible, dir.target)
                    ? 0
                    : unobserved_hostile_site_prior(board, country, board.tiles[dir.target]);
                dst->target_unobserved_prior = pri_ssf.target_unobserved_prior = prior;
            }
            const int imp = site_importance(board.tiles[dir.target]);
            dst->attack_target_value = std::max(dst->attack_target_value, imp);
            if (dir.target != pri_ssf.state.target_tile) {
                if (active && world.use_bayesian_eval && !world.legacy_eval) {
                    // Rebind only the two offensive inputs. Pressure,
                    // rearward depth and the local force stay on their line.
                    const auto axis = reach_cache.approach(country, pri_ssf.state.approach_origin, dir.target);
                    pri_ssf.state.geometry.corridor_chokepoint_score = axis.corridor_chokepoint_score;
                    pri_ssf.state.geometry.approach_width = axis.approach_width;
                }
                pri_ssf.state.target_tile = dir.target;
                pri_ssf.single_transfer = active && single_transfer(board, country, dir.target);
                pri_ssf.state.attack_target_value = std::max(20, imp);
                const auto& tcell = board.tiles[static_cast<std::size_t>(dir.target)];
                if (tcell.construction && tcell.construction->type != 4) {
                    pri_ssf.state.geometry.target_fort_level = std::clamp(static_cast<int>(tcell.construction->level), 0, 6);
                    const bool vis_t = is_tile_directly_visible(board, visible, dir.target);
                    pri_ssf.state.geometry.target_fort_durability_pct =
                        (!board.dynamic_battlefield || !vis_t)
                            ? 100
                            : std::clamp(static_cast<int>(tcell.construction->durability), 0, 100);
                } else {
                    pri_ssf.state.geometry.target_fort_level = 0;
                    pri_ssf.state.geometry.target_fort_durability_pct = 100;
                }
            } else {
                pri_ssf.state.attack_target_value = std::max(pri_ssf.state.attack_target_value, imp);
            }
        }
        for (const auto rid : dir.assigned_reserves) {
            committed.emplace(rid, dir.sector);
            const auto found = by_id.find(rid);
            if (found == by_id.end()) continue;
            const auto& res = found->second;
            auto* home = world.find(res.home_sector);
            int source_front = -1;
            if (home) {
                source_front = track_source ? reserve_source_front(board, world, *home, rid, res.tile)
                                            : resolve_subfront_for_tile(board, world, *home, res.tile);
            }
            // Keep the directive, but do not project an unrepresented force as a transfer.
            if (track_source && source_front < 0) continue;
            const bool res_can_land =
                res.category != ArmyCategory::navy ||
                (board.tiles[res.tile].unit && board.tiles[res.tile].unit->transported);
            const int eta = dir.target >= 0 ? reach_cache.reserve_arrival_turns(res.tile, dir.target) : 1;
            constexpr algorithms::ArrivalValue arrival{99, 40, 55, 14};
            const int effective_add = arrival(res.strength, eta);
            if (dst->coalition.target >= 0 && dst->coalition.target == dir.target &&
                dst->coalition.mission == dir.mission && eta <= 3 &&
                (dst->coalition.naval ? res.category == ArmyCategory::navy : res_can_land)) {
                dst->coalition_reserve_strength = std::min(200, dst->coalition_reserve_strength + std::clamp(effective_add, 0, 200));
            }
            if (has_target && site_sector(board, dir.target) == dst->sector &&
                res.home_sector != dst->sector && eta <= 2) {
                // Keep the original assignment and its sector contribution.
                // Its ETA to a different site cannot certify timely cover here.
                // Cap the optimistic proxy only where distance proves a limit.
                const int site = dst->approach_site.tile;
                int credit = effective_add;
                if (active && site >= 0 && site != dir.target) {
                    if (reach_cache.beyond_march_radius(res.tile, site, 2)) credit = 0;
                    else if (eta == 1 && reach_cache.beyond_march_radius(res.tile, site, 1))
                        credit = arrival(res.strength, 2);
                }
                dst->relief_strength = sat_add_int(dst->relief_strength, credit);
            }
            dst->committed_in_strength = sat_add_int(dst->committed_in_strength, res.strength);
            dst->min_reserve_eta = std::min(dst->min_reserve_eta, eta);
            if (res.home_sector != dir.sector) {
                dst->own_strength = sat_add_int(dst->own_strength, effective_add);
                if (res_can_land) dst->land_own_strength = sat_add_int(dst->land_own_strength, effective_add);
                pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, effective_add);
                adjust_arms_for_reserve(pri_ssf.state.own_arms, res.category, effective_add);
                if (home) {
                    home->own_strength = std::max(0, home->own_strength - res.strength);
                    if (res_can_land) home->land_own_strength = std::max(0, home->land_own_strength - res.strength);
                    home->home_thinned_amount = sat_add_int(home->home_thinned_amount, res.strength);
                    auto& home_ssf = home->sim_subfronts[static_cast<std::size_t>(source_front)];
                    home_ssf.state.own_strength = std::max(0, home_ssf.state.own_strength - res.strength);
                    adjust_arms_for_reserve(home_ssf.state.own_arms, res.category, -res.strength);
                }
            } else {
                if (dst->subfront_count == 2 && source_front != pri_idx) {
                    // Moving organic unit from distant secondary sub-front to primary sub-front requires ETA march & debits secondary!
                    auto& sec_ssf = dst->sim_subfronts[static_cast<std::size_t>(source_front)];
                    sec_ssf.state.own_strength = std::max(0, sec_ssf.state.own_strength - res.strength);
                    adjust_arms_for_reserve(sec_ssf.state.own_arms, res.category, -res.strength);
                    pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, effective_add);
                    adjust_arms_for_reserve(pri_ssf.state.own_arms, res.category, effective_add);
                    if (separate_capacity) {
                        // Internal moves cancel in the roster, but the whole
                        // sector and each applicable subset lose the same
                        // travel discount. Unrepresented members stay put.
                        const int delta = effective_add - res.strength;
                        dst->own_strength = sat_add_int(dst->own_strength, delta);
                        if (res_can_land) dst->land_own_strength = sat_add_int(dst->land_own_strength, delta);
                    } else {
                        dst->own_strength =
                            sat_add_int(dst->sim_subfronts[0].state.own_strength, dst->sim_subfronts[1].state.own_strength);
                    }
                } else {
                    // On-subfront unit explicitly tasked gains modest coordinated assault readiness.
                    const int coord_add = std::min(10, effective_add / 25);
                    dst->own_strength = sat_add_int(dst->own_strength, coord_add);
                    if (!separate_capacity && res_can_land)
                        dst->land_own_strength = sat_add_int(dst->land_own_strength, coord_add);
                    pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, coord_add);
                }
            }
        }
        if (!active) apply_support(*dst, pri_ssf.state, dir.support);
    }

    // The order retains its full request for a future allocation. Credit
    // current support only to a force left on the line after all transfers.
    if (active) {
        for (const auto& request : directives) {
            auto* dst = world.find(request.sector);
            if (!dst || dst->player_owned) continue;
            const int idx = std::clamp(dst->primary_subfront, 0, std::clamp(dst->subfront_count, 1, 2) - 1);
            auto& line = dst->sim_subfronts[static_cast<std::size_t>(idx)].state;
            if (line.own_strength <= 0) continue;
            apply_support(*dst, line, project_order(request, *dst, active).support);
        }
    }

    // Track uncommitted mobile reserves per AI sector (domain-separated: up to 4 land + 2 naval) for Ply 3 counteraction.
    for (const auto& res : reserve_pool) {
        if (committed.contains(res.identity)) continue;
        if (auto* home = world.find(res.home_sector); home && !home->player_owned) {
            home->uncommitted_reserve_strength = sat_add_int(home->uncommitted_reserve_strength, res.strength);
            if (home->best_uncommitted_unit_id == 0) {
                home->best_uncommitted_unit_id = res.identity;
                home->best_uncommitted_tile = res.tile;
                home->best_uncommitted_movement = std::max(1, res.movement);
            }
            const bool is_navy =
                res.category == ArmyCategory::navy &&
                (!board.tiles[res.tile].unit || !board.tiles[res.tile].unit->transported);
            int same_domain = 0;
            for (const auto& existing : home->uncommitted_reserves) {
                if (existing.is_navy == is_navy) ++same_domain;
            }
            if (same_domain < (is_navy ? 2 : 4)) {
                home->uncommitted_reserves.push_back(
                    SectorActor{res.identity, res.tile, res.strength, std::max(1, res.movement), is_navy, false,
                                country, res.category,
                                board.tiles[res.tile].unit && board.tiles[res.tile].unit->transported});
            }
        }
    }

    // Snapshot pre-combat strength after legal reserve transfers so marching reserves are not miscounted as casualties.
    for (auto& sec_st : world.sectors) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.initial_own_strength = ssf.state.own_strength;
        }
    }

    int commander_mod = 0;
    int hyst_pen = 0;
    int stall_pen = 0;
    for (const auto& request : directives) {
        auto* st = world.find(request.sector);
        if (!st || st->player_owned) continue;
        const auto dir = project_order(request, *st, active);

        const auto& syn = *st->commander;
        if (syn.lead_commander_id >= 0) {
            commander_notes.push_back("s" + std::to_string(dir.sector) + ":" + syn.attribution_summary);
            const bool committed_res = !dir.assigned_reserves.empty();
            st->commander_attack_mod =
                static_cast<int>(syn.traits.risk_appetite) * 6 + syn.command_alignment / 3 +
                (committed_res ? static_cast<int>(syn.traits.concentration_bias) * 5 : 0);
            st->commander_defense_mod =
                static_cast<int>(syn.traits.retreat_threshold) * 5 + syn.experience_stability / 2;
            commander_mod +=
                (dir.mission == FrontMission::advance ? st->commander_attack_mod : st->commander_defense_mod);
            if (committed_res) {
                commander_mod += dir.mission == FrontMission::advance
                                     ? 4 * (syn.command_alignment - 4)
                                     : 2 * (syn.experience_stability - 2);
            }
            commander_mod += committed_res ? -static_cast<int>(syn.traits.reserve_threshold) * 2 + syn.nobility_weight / 2
                                           : static_cast<int>(syn.traits.reserve_threshold) * 2 + syn.nobility_weight / 4;
            commander_mod += dir.recognition;
        }

        // Hysteresis penalty against flipping prior theater commitments (lifted once an offensive objective is captured,
        // when switching to defend a newly threatened home city, or once an offensive stalls past its transit window).
        int dir_switch = 0;
        bool stalled_same_target = false;
        if (const auto prev = nation.theater_directives.find(dir.sector); prev != nation.theater_directives.end()) {
            const auto& old = prev->second;
            const bool old_advance_completed =
                calibrated && old.mission == FrontMission::advance &&
                (old.target < 0 || old.target >= board.grid.tile_count() ||
                 (is_target_known_non_hostile(board, country, visible, old.target) &&
                  battle_round - old.committed_round >= 2));
            const bool old_ownership_stale =
                defs.ai_ablation.operator_trial.coord_stale_objective_ownership_guard(country) &&
                validate_directive_objective_ownership(board, country, visible, old.mission, old.target) !=
                    StaleObjectiveOwnershipStatus::valid;
            // Switching is charged once, after combining the returns. Match
            // the decision's threat estimate against this plan's own allocation.
            // Hypothetical contacts still affect combat within each draw.
            const int home_threat = CandidateDecision::active(country)
                                        ? st->home_threat_at_order
                                        : (st->city_threatened ? st->enemy_strength : 0);
            const bool emergency_home_defense =
                calibrated && old.mission == FrontMission::advance && dir.mission == FrontMission::defend &&
                static_cast<std::int64_t>(st->own_strength) + st->allied_strength / 2 < home_threat;
            const int elapsed = battle_round - old.committed_round;
            const int cur_dist =
                (st->lead_own_tile >= 0 && old.target >= 0 && old.target < board.grid.tile_count())
                    ? board.grid.distance(st->lead_own_tile, old.target)
                    : 2;
            const int stall_threshold = std::clamp(3 + cur_dist / 2, 4, 9);
            const bool actively_closing =
                (nation.front.sector == dir.sector && nation.front.target == old.target && nation.front.stalled == 0 &&
                 battle_round > nation.front.issued_round);
            const bool stalled_prior = calibrated && !defs.ai_ablation.stall_rot_disabled(country) &&
                                       old.mission == FrontMission::advance && !actively_closing &&
                                       elapsed >= stall_threshold + 1;
            if (calibrated && !defs.ai_ablation.stall_rot_disabled(country) && old.mission == FrontMission::advance &&
                dir.mission == FrontMission::advance && dir.target == old.target && !actively_closing &&
                elapsed >= stall_threshold) {
                stall_pen += 12 * std::min(10, elapsed - stall_threshold + 1);
                stalled_same_target = elapsed >= stall_threshold + 1;
            } else if (!stalled_prior && !old_advance_completed && !old_ownership_stale && !emergency_home_defense) {
                const int hyst_base =
                    (world.use_bayesian_eval && !world.legacy_eval) ? std::max(4, config.switch_hysteresis_base / 2)
                                                                    : config.switch_hysteresis_base;
                if (old.target >= 0 && (old.mission != dir.mission || old.target != dir.target)) {
                    dir_switch += hyst_base;
                }
                for (const auto old_id : old.assigned_reserves) {
                    if (CandidateDecision::active(country) &&
                        !renewable_reserve(board, defs, by_id, reach_cache, old_id, old.target)) continue;
                    if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), old_id) ==
                        dir.assigned_reserves.end()) {
                        dir_switch += hyst_base / 2;
                    }
                }
                if (syn.lead_commander_id >= 0) {
                    dir_switch = std::max(0, dir_switch - syn.experience_stability / 2);
                }
            }
        }
        hyst_pen += dir_switch;

        const bool has_valid_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        const bool pure_naval_vs_land =
            calibrated && dir.mission == FrontMission::advance && st->land_own_strength <= 0 &&
            inland_target(board, dir.target);
        const int target_dist =
            (dir.target == st->best_attack_target)
                ? st->best_target_distance
                : ((st->lead_own_tile >= 0 && has_valid_target) ? board.grid.distance(st->lead_own_tile, dir.target)
                                                                : 4);
        const int hex_speed = std::max(2, st->lead_own_movement / 2);
        const int march_turns = calibrated ? std::max(1, (target_dist + hex_speed - 1) / hex_speed) : 1;

        if (world.use_bayesian_eval && !world.legacy_eval) {
            const int n_sf = std::clamp(st->subfront_count, 1, 2);
            const int pri_idx = std::clamp(st->primary_subfront, 0, n_sf - 1);
            if (active) {
                st->order_march_turns = march_turns;
                st->order_stalled = stalled_same_target;
                st->order_naval_barrier = pure_naval_vs_land;
            }
            // A typed link effect belongs to the original partition even if
            // another subfront now leads. Apply once, before either forecast.
            if (dir.mission == FrontMission::restore_supply &&
                (!active || st->interrupted_link_tile < 0 || dir.target == st->interrupted_link_tile)) {
                auto& linked = st->sim_subfronts[static_cast<std::size_t>(st->link_front())];
                linked.supply_cut = false;
                linked.state.supply_health = std::min(100, linked.state.supply_health + 28);
            }
            for (int k = 0; k < n_sf; ++k) {
                auto& ssf = st->sim_subfronts[static_cast<std::size_t>(k)];
                ssf.commander_attack_mod = (k == pri_idx) ? st->commander_attack_mod : 0;
                ssf.commander_defense_mod = (k == pri_idx) ? st->commander_defense_mod : 0;
                const int other_foe = opening_peer_pressure(*st, k, active);
                if (k == pri_idx) {
                    ssf.mission = dir.mission;
                    if (!CandidateDecision::active(country) && dir.mission == FrontMission::advance &&
                        has_valid_target && ssf.state.enemy_strength == 0 &&
                        ssf.target_unobserved_prior == 0 && board.tiles[dir.target].construction &&
                        board.tiles[dir.target].construction->type != 4 &&
                        !is_tile_directly_visible(board, visible, dir.target)) {
                        ssf.target_unobserved_prior = epistemic_unobserved_site_threat(board.tiles[dir.target]);
                    }
                    if (ssf.target_unobserved_prior > 0) {
                        ssf.state.intel_confidence =
                            std::min(ssf.state.intel_confidence > 0 ? ssf.state.intel_confidence : 60, 65);
                        st->intel_confidence = std::min(st->intel_confidence > 0 ? st->intel_confidence : 60, 65);
                    }
                    if (dir.mission == FrontMission::advance) {
                        ssf.state.supply_health = std::max(15, ssf.state.supply_health - 6);
                        if (ssf.state.key_city_tile >= 0 && has_valid_target &&
                            board.grid.distance(ssf.state.key_city_tile, dir.target) > 10 &&
                            static_cast<std::int64_t>(ssf.state.own_strength) <
                                static_cast<std::int64_t>(std::max(1, ssf.state.enemy_strength)) * 2) {
                            ssf.state.supply_health = std::max(15, ssf.state.supply_health - 12);
                        }
                    } else if (dir.mission == FrontMission::regroup) {
                        ssf.state.supply_health = std::min(100, ssf.state.supply_health + 20);
                    }
                    update_subfront_bayesian(ssf, n_sf, other_foe, march_turns, pure_naval_vs_land, stalled_same_target,
                                             true);
                } else {
                    // Secondary sub-front fights/holds strictly with its own organic forces (no reserve teleportation!).
                    ssf.mission = ssf.state.city_threatened ? FrontMission::defend : ssf.state.suggested_mission;
                    const int sec_march = std::max(1, (ssf.state.best_target_distance + 2) / 3);
                    update_subfront_bayesian(ssf, n_sf, other_foe, sec_march, false, false, true);
                }
            }
            sync_sector_totals_from_subfronts(*st);
            continue;
        }

        // Legacy Lanchester transition path (when legacy_eval or use_lanchester_uncalibrated ablation is enabled).
        const std::int64_t eff_own =
            pure_naval_vs_land
                ? (static_cast<std::int64_t>(st->own_strength) / 2 + st->commander_attack_mod)
                : (static_cast<std::int64_t>(st->own_strength) + st->allied_strength / 2 +
                   (dir.mission == FrontMission::advance ? st->commander_attack_mod * 2 : 0));
        const int prior_foe =
            (calibrated && dir.mission == FrontMission::advance && dir.target == st->best_attack_target)
                ? st->target_unobserved_prior
                : (calibrated && dir.mission == FrontMission::advance && has_valid_target && st->enemy_strength == 0 &&
                           board.tiles[dir.target].construction && board.tiles[dir.target].construction->type != 4
                       ? epistemic_unobserved_site_threat(board.tiles[dir.target])
                       : 0);
        if (prior_foe > 0) {
            st->intel_confidence = std::min(st->intel_confidence > 0 ? st->intel_confidence : 60, 65);
        }
        const std::int64_t effective_enemy = std::max(st->enemy_strength, prior_foe);
        const std::int64_t foe = std::max<std::int64_t>(1, effective_enemy);
        const int horizon_pct = !calibrated || march_turns <= 2 ? 100 : (10000 / (100 + 28 * (march_turns - 2)));
        const bool within_capture_horizon =
            (!calibrated || march_turns <= 3) && !stalled_same_target && !pure_naval_vs_land;

        if (dir.mission == FrontMission::advance) {
            if (effective_enemy == 0 && eff_own >= 40) {
                st->target_captured = within_capture_horizon;
                st->advance_momentum = (32 + st->attack_target_value / 3) * horizon_pct / 100;
                st->own_strength = static_cast<int>((static_cast<std::int64_t>(st->own_strength) * 94LL) / 100LL);
                st->supply_health = std::max(15, st->supply_health - 5);
            } else if (effective_enemy == 0) {
                st->target_captured = false;
                st->advance_momentum = 0;
            } else if (eff_own * 2 >= foe * 5) {
                const int over_25 = static_cast<int>(std::clamp<std::int64_t>((eff_own * 10LL) / foe - 25, 0, 20));
                st->target_captured = within_capture_horizon;
                st->advance_momentum = (32 + st->attack_target_value / 3) * horizon_pct / 100;
                st->enemy_strength =
                    static_cast<int>((static_cast<std::int64_t>(st->enemy_strength) * (55 - over_25 / 3)) / 100LL);
                st->own_strength =
                    static_cast<int>((static_cast<std::int64_t>(st->own_strength) * (85 + over_25 / 4)) / 100LL);
                st->supply_health = std::max(15, st->supply_health - 6);
            } else if (eff_own * 2 >= foe * 3) {
                st->target_captured =
                    within_capture_horizon && (st->commander_attack_mod >= 12 && st->min_reserve_eta <= 2);
                st->advance_momentum = (26 + st->attack_target_value / 3) * horizon_pct / 100;
                st->enemy_strength = static_cast<int>((static_cast<std::int64_t>(st->enemy_strength) * 68LL) / 100LL);
                st->own_strength = static_cast<int>((static_cast<std::int64_t>(st->own_strength) * 84LL) / 100LL);
                st->supply_health = std::max(15, st->supply_health - 6);
            } else if (eff_own * 4 >= foe * 3) {
                st->target_captured = false;
                st->advance_momentum = ((st->suggested_mission == FrontMission::advance ? 22 : 10) +
                                        std::min(22, st->attack_target_value / 4)) *
                                       horizon_pct / 100;
                st->enemy_strength = static_cast<int>((static_cast<std::int64_t>(st->enemy_strength) * 78LL) / 100LL);
                st->own_strength = static_cast<int>((static_cast<std::int64_t>(st->own_strength) * 84LL) / 100LL);
                st->supply_health = std::max(15, st->supply_health - 7);
            } else {
                st->target_captured = false;
                st->own_strength = static_cast<int>((static_cast<std::int64_t>(st->own_strength) * 76LL) / 100LL);
                st->supply_health = std::max(10, st->supply_health - 10);
            }
            if (pure_naval_vs_land) {
                st->advance_momentum = std::min(st->advance_momentum, 18);
            }
            if (calibrated && st->key_city_tile >= 0 && dir.target >= 0 && dir.target < board.grid.tile_count() &&
                board.grid.distance(st->key_city_tile, dir.target) > 10 && eff_own < foe * 2) {
                st->supply_health = std::max(15, st->supply_health - 12);
            }
            if (st->key_city_tile >= 0) {
                st->key_city_held =
                    (static_cast<std::int64_t>(st->own_strength) * 5 >=
                     static_cast<std::int64_t>(st->enemy_strength) * 2) ||
                    st->enemy_strength == 0 || !st->city_threatened;
            }
        } else if (dir.mission == FrontMission::defend) {
            const int base_city_defense =
                st->own_strength > 0 ? std::min(st->own_strength / 2, st->key_city_value / 3) : 0;
            const int city_defense = (base_city_defense * st->key_city_defense_permille) / 1000;
            const std::int64_t fort_bonus =
                static_cast<std::int64_t>(st->own_strength) / 4 + city_defense + st->commander_defense_mod * 3;
            const std::int64_t def_eff =
                static_cast<std::int64_t>(st->own_strength) + fort_bonus + st->allied_strength / 3;
            st->key_city_held =
                (st->key_city_tile >= 0) &&
                (!st->city_threatened || (def_eff * 5 >= static_cast<std::int64_t>(st->enemy_strength) * 2));
            st->enemy_strength = static_cast<int>((static_cast<std::int64_t>(st->enemy_strength) * 82LL) / 100LL);
            st->own_strength = static_cast<int>(
                (static_cast<std::int64_t>(st->own_strength) * (st->enemy_strength > 0 || st->city_threatened ? 92LL : 98LL)) /
                100LL);
        } else if (dir.mission == FrontMission::restore_supply) {
            st->supply_cut = false;
            st->supply_health = std::min(100, st->supply_health + 28);
            st->key_city_held =
                (st->key_city_tile >= 0) &&
                (!st->city_threatened ||
                 (static_cast<std::int64_t>(st->own_strength) + st->allied_strength / 3) * 4 >= st->enemy_strength);
        } else {
            st->supply_health = std::min(100, st->supply_health + 20);
            st->own_strength = sat_add_int(st->own_strength, std::min(30, st->own_strength / 8));
            st->key_city_held =
                (st->key_city_tile >= 0) &&
                (!st->city_threatened ||
                 (static_cast<std::int64_t>(st->own_strength) + st->allied_strength / 3) * 4 >= st->enemy_strength);
        }
    }

    const int capped_hyst = (world.use_bayesian_eval && !world.legacy_eval) ? std::min(hyst_pen, 24) : hyst_pen;
    switch_penalty = capped_hyst + stall_pen;
    world.command_coordination = commander_mod;
    for (const auto& sector : world.sectors) {
        if (sector.coalition.target >= 0 && sector.mission == sector.coalition.mission &&
            sector.target_tile == sector.coalition.target &&
            (sector.coalition.naval || sector.land_own_strength > 0)) {
            const int organic = committed.contains(sector.coalition.local_corps) ? 0 : sector.coalition.local_strength;
            const int support = sector.coalition_reserve_strength;
            world.command_coordination += sector.coalition.value * std::min(100, organic + support) / 100 +
                                          std::min(20, support / 8);
        }
    }
    // A plan's departure cannot rewrite the decision-time distance used to
    // assess its prior order. Rebind only the subsequent response world.
    if (active && !committed.empty()) {
        for (auto& sector : world.sectors) {
            const auto left = [&](std::uint64_t id) {
                const auto pos = committed.find(id);
                return pos != committed.end() && pos->second != sector.sector;
            };
            if (!left(sector.lead_own_unit_id) && !left(sector.land_lead_unit_id)) continue;
            SectorLeaders remaining;
            for (const auto& unit : sector.local_roster.units) {
                if (left(unit.identity)) continue;
                const auto& own = *board.tiles[unit.tile].unit;
                remaining.consider(unit, defs.armies.at(own.definition_index).movement);
            }
            sector.bind_leaders(remaining);
        }
    }
    const int base_world_score = evaluate_abstract_world(world, defs, country, nation, tape);
    return {std::move(world), base_world_score};
}

// Domain-separated visible + determinized-ghost enemy reachability selector:
// 1. Tries `s.lead_enemy_tile` first (preserving exact parity when lead actor is domain-compatible).
// 2. If unreachable (or if lead actor is absent in a fogged sector), scans same-sector `visible_enemies`
//    (including virtual determinized ghost actors via `route_virtual`).
// 3. Optionally scans adjacent-sector `visible_enemies` within reach bound for sector-border targets.
} // namespace ew4::rules::theater_search
