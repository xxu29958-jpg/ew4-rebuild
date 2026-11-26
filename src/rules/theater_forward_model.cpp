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
} // namespace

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
    const auto pred = default_calibrated_combat_model().predict_all(fv);
    ssf.predictive_sigma = pred.combined_epistemic_sigma();

    // Smooth calibrated front-hold probability.
    const std::int64_t eff_own = static_cast<std::int64_t>(ssf.state.own_strength) + ssf.state.allied_strength / 2;
    const float threatened_outnumbered_ratio =
        (ssf.state.city_threatened && static_cast<std::int64_t>(ssf.state.enemy_strength) > eff_own)
            ? std::clamp(static_cast<float>((static_cast<double>(eff_own) + 30.0) /
                                            (static_cast<double>(ssf.state.enemy_strength) + 30.0)),
                         0.25f, 1.0f)
            : 1.0f;
    if (ssf.state.key_city_tile < 0) {
        ssf.p_front_hold = 0.0f;
        ssf.key_city_held = false;
    } else if (!ssf.state.city_threatened && ssf.state.enemy_strength <= 0) {
        ssf.p_front_hold = 0.99f;
        ssf.key_city_held = true;
    } else if (!ssf.state.city_threatened) {
        ssf.p_front_hold = std::clamp(0.55f + 0.44f * pred.p_front_hold, 0.55f, 0.99f);
        ssf.key_city_held = true;
    } else {
        float ph = std::clamp(pred.p_front_hold, 0.02f, 0.98f);
        if (ssf.state.own_strength <= 0 && ssf.state.allied_strength <= 0) {
            ph = std::min(ph, 0.08f);
        } else if (ssf.mission == FrontMission::advance && threatened_outnumbered_ratio < 1.0f) {
            // Leaving a besieged home city undermanned to pursue an outnumbered offensive exposes the garrison.
            ph = std::clamp(ph * (0.35f + 0.65f * threatened_outnumbered_ratio), 0.04f, ph);
        } else if (ssf.mission == FrontMission::defend) {
            // Active garrison posture corrects mild observational selection bias on defend missions.
            ph = std::clamp(ph + 0.08f * (1.0f - ph), 0.02f, 0.99f);
        }
        ssf.p_front_hold = ph;
        ssf.key_city_held = (ph >= 0.50f);
    }

    // Smooth calibrated siege capture probability.
    if (ssf.mission == FrontMission::advance && ssf.state.target_tile >= 0 && eff_own >= 30) {
        float pc = pred.p_siege_capture;
        if (pure_naval_vs_land) pc *= 0.15f;
        if (stalled_same_target) pc *= 0.35f;
        if (threatened_outnumbered_ratio < 1.0f) pc *= threatened_outnumbered_ratio;
        ssf.p_siege_capture = std::clamp(pc, 0.0f, 0.98f);
        ssf.target_captured = (ssf.p_siege_capture >= 0.50f);
        const float horiz_scale = march_turns <= 2 ? 1.0f : (1.0f / (1.0f + 0.22f * static_cast<float>(march_turns - 2)));
        const float force_mom_scale =
            ssf.state.enemy_strength > 0
                ? std::clamp(static_cast<float>((static_cast<double>(eff_own) + 30.0) /
                                                (static_cast<double>(ssf.state.enemy_strength) + 30.0)),
                             0.20f, 1.25f)
                : 1.0f;
        ssf.advance_momentum_f =
            (16.0f + 0.25f * static_cast<float>(ssf.state.attack_target_value)) *
            ssf.p_siege_capture * horiz_scale * force_mom_scale * threatened_outnumbered_ratio *
            (pure_naval_vs_land ? 0.35f : 1.0f);
    } else {
        ssf.p_siege_capture = 0.0f;
        ssf.target_captured = false;
        ssf.advance_momentum_f = 0.0f;
    }

    if (apply_attrition) {
        float own_loss = std::clamp(pred.friendly_attrition_mean, 0.0f, 0.85f);
        float foe_loss = std::clamp(pred.enemy_attrition_mean, 0.0f, 0.85f);
        if (ssf.state.enemy_strength <= 0 && ssf.target_unobserved_prior <= 0) {
            own_loss *= 0.12f;
            foe_loss = 0.0f;
        } else if (ssf.mission == FrontMission::regroup) {
            own_loss *= 0.35f;
            foe_loss *= 0.25f;
        } else if (ssf.mission == FrontMission::restore_supply) {
            own_loss *= 0.45f;
            foe_loss *= 0.35f;
        }
        ssf.state.own_strength =
            std::max(0, static_cast<int>(std::lround(static_cast<double>(ssf.state.own_strength) * (1.0 - own_loss))));
        ssf.state.enemy_strength =
            std::max(0, static_cast<int>(std::lround(static_cast<double>(ssf.state.enemy_strength) * (1.0 - foe_loss))));
    }
}

int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatDefinitions& defs, int country,
                            const CombatCountrySnapshot& nation) {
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
        double score_d = static_cast<double>(world.command_coordination);
        for (const auto& s : world.sectors) {
            if (s.player_owned) continue;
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
                    score_d += static_cast<double>(ssf.p_front_hold) * hold_gain -
                               (1.0 - static_cast<double>(ssf.p_front_hold)) * loss_pen;
                }

                // 2. V_cap: Smooth expected objective capture + momentum value.
                if (ssf.mission == FrontMission::advance && sf.target_tile >= 0) {
                    const double cap_val = 52.0 + static_cast<double>(sf.attack_target_value);
                    score_d += static_cast<double>(ssf.p_siege_capture) * cap_val +
                               static_cast<double>(ssf.advance_momentum_f);
                }
                const std::int64_t eff_own_sf =
                    static_cast<std::int64_t>(sf.own_strength) + sf.allied_strength / 2;
                if (!sf.city_threatened && sf.suggested_mission == FrontMission::advance &&
                    eff_own_sf >= sf.enemy_strength &&
                    (ssf.mission == FrontMission::defend || ssf.mission == FrontMission::regroup)) {
                    score_d -= 18.0;
                }

                // 3. V_force: Smooth log-ratio combat balance + calibrated net casualty exchange (own + foe attrition).
                if (sf.enemy_strength > 0) {
                    const double eff_own = static_cast<double>(sf.own_strength) + 0.5 * static_cast<double>(sf.allied_strength);
                    const double foe_d = static_cast<double>(sf.enemy_strength);
                    const double log_r = std::log((eff_own + 30.0) / (foe_d + 30.0));
                    score_d += 36.0 * std::tanh(log_r * 1.15);
                    score_d += std::clamp((eff_own - foe_d) / 14.0, -40.0, 40.0);
                } else {
                    score_d += std::min(22.0, static_cast<double>(sf.own_strength) / 18.0);
                }
                const double own_delta =
                    static_cast<double>(sf.own_strength) - static_cast<double>(ssf.initial_own_strength);
                const double raw_foe_lost =
                    std::max(0.0, static_cast<double>(ssf.initial_enemy_strength) - static_cast<double>(sf.enemy_strength));
                // Bound attributed enemy casualties by our own engaged combat mass so a small screen never gets
                // rewarded for advancing into an overwhelming stack purely from large-denominator enemy attrition.
                const double credited_foe_lost =
                    std::min(raw_foe_lost, static_cast<double>(std::max(0, ssf.initial_own_strength)) * 0.85);
                score_d += std::clamp((own_delta + 0.5 * credited_foe_lost) / 6.0, -55.0, 55.0);

                // 4. V_sup: Supply continuity & isolation avoidance.
                score_d += static_cast<double>(sf.supply_health) / 3.0;
                if (ssf.supply_cut) score_d -= 45.0;

                // 5. Posterior predictive epistemic risk penalty (-lambda_risk * stakes * sigma).
                const double stakes =
                    std::min(160.0, (sf.key_city_tile >= 0 ? static_cast<double>(sf.key_city_value) : 20.0) +
                                        (ssf.mission == FrontMission::advance ? static_cast<double>(sf.attack_target_value)
                                                                              : 0.0));
                score_d -= lambda_risk_local * stakes * static_cast<double>(ssf.predictive_sigma);
            }

            if (s.approaching_strength > 0) {
                const std::int64_t cover =
                    std::max<std::int64_t>(0, static_cast<std::int64_t>(s.initial_own_strength) - s.home_thinned_amount) +
                    s.relief_strength;
                const double exposed =
                    static_cast<double>(std::max<std::int64_t>(0, static_cast<std::int64_t>(s.approaching_strength) - cover)) /
                    static_cast<double>(s.approaching_strength);
                score_d -= exposed * (80.0 + s.key_city_value);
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
        return static_cast<int>(std::lround(score_d));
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
        st.coalition = s.coalition;
        st.own_strength = s.summary.own_strength;
        st.land_own_strength = s.land_own_strength;
        st.initial_own_strength = s.summary.own_strength;
        st.approaching_strength = s.approaching_strength;
        st.pre_reaction_own_strength = s.summary.own_strength;
        st.enemy_strength = s.summary.enemy_threat;
        st.land_enemy_strength = s.land_enemy_strength;
        st.allied_strength =
            std::max(s.allied_sector_strength, std::max(0, s.allied_nearby_strength - s.summary.own_strength));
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
        st.lead_own_unit_id = s.lead_own_unit_id;
        st.lead_own_tile = s.lead_own_tile;
        st.lead_own_movement = s.lead_own_movement;
        st.land_lead_unit_id = s.land_lead_unit_id;
        st.land_lead_tile = s.land_lead_tile;
        st.land_lead_movement = s.land_lead_movement;
        st.lead_enemy_unit_id = s.lead_enemy_unit_id;
        st.lead_enemy_tile = s.lead_enemy_tile;
        st.lead_enemy_strength = s.lead_enemy_strength;
        st.lead_enemy_movement = s.lead_enemy_movement;
        st.visible_enemies = s.visible_enemies;
        st.suggested_mission = s.summary.suggested_mission;
        st.player_owned = s.summary.player_owned;
        st.has_naval_force = s.has_naval_force;
        st.key_city_held = st.key_city_tile >= 0;
        st.city_threatened = s.best_defend_city >= 0;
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
            ssf.supply_cut = s.has_interrupted_link && (k == st.primary_subfront);
            ssf.key_city_held = ssf.state.key_city_tile >= 0;
            ssf.p_front_hold = ssf.key_city_held ? 0.90f : 0.0f;
            if (ssf.state.attack_target_value <= 0) ssf.state.attack_target_value = 20;
        }
        world.sectors.push_back(std::move(st));
    }
    return world;
}

std::pair<AbstractTheaterWorld, int> simulate_friendly_action_on_world(
    const CombatSnapshot& board, const CombatDefinitions& defs, int battle_round, int country,
    const std::vector<std::uint8_t>& visible, const AbstractTheaterWorld& base_world,
    const std::vector<ReserveUnit>& reserve_pool, const std::map<std::uint64_t, ReserveUnit>& by_id,
    ReachabilityCache& reach_cache, const JointSearchConfig& config, JointCandidate& cand,
    std::vector<std::string>& commander_notes) {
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
    std::set<std::uint64_t> committed;

    auto nearest_subfront_idx = [&](const AbstractSectorState& sec_st, int tile) -> int {
        return resolve_subfront_for_tile(board, world, sec_st, tile);
    };

    // 1. Apply explicit cross-theater and intratheater reserve movements with ETA attenuation and home debit.
    //    Under SCSA, directives and incoming reserves route strictly to `primary_subfront` (no teleportation!).
    for (const auto& dir : cand.directives) {
        auto* dst = world.find(dir.sector);
        if (!dst) continue;
        dst->mission = dir.mission;
        dst->priority = dir.priority;
        dst->target_tile = dir.target;
        const int pri_idx = std::clamp(dst->primary_subfront, 0, std::clamp(dst->subfront_count, 1, 2) - 1);
        auto& pri_ssf = dst->sim_subfronts[static_cast<std::size_t>(pri_idx)];
        pri_ssf.mission = dir.mission;
        const bool has_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        if (has_target && dir.mission == FrontMission::advance) {
            const int imp = site_importance(board.tiles[dir.target]);
            dst->attack_target_value = std::max(dst->attack_target_value, imp);
            if (dir.target != pri_ssf.state.target_tile) {
                pri_ssf.state.target_tile = dir.target;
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
            committed.insert(rid);
            const auto found = by_id.find(rid);
            if (found == by_id.end()) continue;
            const auto& res = found->second;
            const bool res_can_land =
                res.category != ArmyCategory::navy ||
                (board.tiles[res.tile].unit && board.tiles[res.tile].unit->transported);
            const int eta =
                dir.target >= 0
                    ? reach_cache.arrival_turns(res.tile, dir.target, board.tiles[res.tile].unit->definition_index)
                    : 1;
            const int atten = eta >= 99 ? 40 : std::max(55, 100 - 14 * (eta - 1));
            const int effective_add = static_cast<int>((static_cast<std::int64_t>(res.strength) * atten) / 100LL);
            if (dst->coalition.target >= 0 && dst->coalition.target == dir.target &&
                dst->coalition.mission == dir.mission && eta <= 3 &&
                (dst->coalition.naval ? res.category == ArmyCategory::navy : res_can_land)) {
                dst->coalition_reserve_strength = std::min(200, dst->coalition_reserve_strength + std::clamp(effective_add, 0, 200));
            }
            if (has_target && site_sector(board, dir.target) == dst->sector &&
                res.home_sector != dst->sector && eta <= 2) {
                dst->relief_strength = sat_add_int(dst->relief_strength, effective_add);
            }
            dst->committed_in_strength = sat_add_int(dst->committed_in_strength, res.strength);
            dst->min_reserve_eta = std::min(dst->min_reserve_eta, eta);
            if (res.home_sector != dir.sector) {
                dst->own_strength = sat_add_int(dst->own_strength, effective_add);
                if (res_can_land) dst->land_own_strength = sat_add_int(dst->land_own_strength, effective_add);
                pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, effective_add);
                adjust_arms_for_reserve(pri_ssf.state.own_arms, res.category, effective_add);
                if (auto* home = world.find(res.home_sector)) {
                    home->own_strength = std::max(0, home->own_strength - res.strength);
                    if (res_can_land) home->land_own_strength = std::max(0, home->land_own_strength - res.strength);
                    home->home_thinned_amount = sat_add_int(home->home_thinned_amount, res.strength);
                    const int hsf = nearest_subfront_idx(*home, res.tile);
                    auto& home_ssf = home->sim_subfronts[static_cast<std::size_t>(hsf)];
                    home_ssf.state.own_strength = std::max(0, home_ssf.state.own_strength - res.strength);
                    adjust_arms_for_reserve(home_ssf.state.own_arms, res.category, -res.strength);
                }
            } else {
                const int src_sf = nearest_subfront_idx(*dst, res.tile);
                if (dst->subfront_count == 2 && src_sf != pri_idx) {
                    // Moving organic unit from distant secondary sub-front to primary sub-front requires ETA march & debits secondary!
                    auto& sec_ssf = dst->sim_subfronts[static_cast<std::size_t>(src_sf)];
                    sec_ssf.state.own_strength = std::max(0, sec_ssf.state.own_strength - res.strength);
                    adjust_arms_for_reserve(sec_ssf.state.own_arms, res.category, -res.strength);
                    pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, effective_add);
                    adjust_arms_for_reserve(pri_ssf.state.own_arms, res.category, effective_add);
                    dst->own_strength =
                        sat_add_int(dst->sim_subfronts[0].state.own_strength, dst->sim_subfronts[1].state.own_strength);
                } else {
                    // On-subfront unit explicitly tasked gains modest coordinated assault readiness.
                    const int coord_add = std::min(10, effective_add / 25);
                    dst->own_strength = sat_add_int(dst->own_strength, coord_add);
                    if (res_can_land) dst->land_own_strength = sat_add_int(dst->land_own_strength, coord_add);
                    pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, coord_add);
                }
            }
        }
        // Budget floor sustains local industrial replacements / cohesive defense.
        const int budget_boost = std::min(28, dir.budget_floor.money / 6 + dir.budget_floor.industry / 2);
        dst->own_strength = sat_add_int(dst->own_strength, budget_boost);
        pri_ssf.state.own_strength = sat_add_int(pri_ssf.state.own_strength, budget_boost);
        if (dst->land_own_strength > 0 || !dst->has_naval_force) {
            dst->land_own_strength = sat_add_int(dst->land_own_strength, budget_boost);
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
    for (const auto& dir : cand.directives) {
        auto* st = world.find(dir.sector);
        if (!st || st->player_owned) continue;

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
            commander_mod += (dir.priority >= 60 || committed_res) ? syn.merit_recognition / 2 : syn.merit_recognition / 4;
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
            const bool emergency_home_defense =
                calibrated && st->city_threatened && old.mission == FrontMission::advance &&
                dir.mission == FrontMission::defend &&
                (static_cast<std::int64_t>(st->own_strength) + st->allied_strength / 2 < st->enemy_strength);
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
            } else if (!stalled_prior && !old_advance_completed && !emergency_home_defense) {
                const int hyst_base =
                    (world.use_bayesian_eval && !world.legacy_eval) ? std::max(4, config.switch_hysteresis_base / 2)
                                                                    : config.switch_hysteresis_base;
                if (old.target >= 0 && (old.mission != dir.mission || old.target != dir.target)) {
                    dir_switch += hyst_base;
                }
                for (const auto old_id : old.assigned_reserves) {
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
        const bool land_target = has_valid_target && board.tiles[dir.target].terrain_id != 1;
        bool target_near_sea = !land_target;
        if (calibrated && land_target && st->land_own_strength <= 0) {
            for (int nb : board.grid.neighbors(dir.target)) {
                if (nb >= 0 && board.tiles[nb].active && board.tiles[nb].terrain_id == 1) {
                    target_near_sea = true;
                    break;
                }
            }
        }
        const bool pure_naval_vs_land =
            calibrated && dir.mission == FrontMission::advance && land_target && st->land_own_strength <= 0 &&
            !target_near_sea;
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
            for (int k = 0; k < n_sf; ++k) {
                auto& ssf = st->sim_subfronts[static_cast<std::size_t>(k)];
                ssf.commander_attack_mod = (k == pri_idx) ? st->commander_attack_mod : 0;
                ssf.commander_defense_mod = (k == pri_idx) ? st->commander_defense_mod : 0;
                const int other_foe =
                    (n_sf == 2) ? st->sim_subfronts[static_cast<std::size_t>(1 - k)].state.enemy_strength : 0;
                if (k == pri_idx) {
                    ssf.mission = dir.mission;
                    if (dir.mission == FrontMission::advance && has_valid_target && ssf.state.enemy_strength == 0 &&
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
                    } else if (dir.mission == FrontMission::restore_supply) {
                        ssf.supply_cut = false;
                        ssf.state.supply_health = std::min(100, ssf.state.supply_health + 28);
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
    cand.switch_penalty = capped_hyst + stall_pen;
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
    const int base_world_score = evaluate_abstract_world(world, defs, country, nation);
    return {std::move(world), base_world_score};
}

// Domain-separated visible + determinized-ghost enemy reachability selector:
// 1. Tries `s.lead_enemy_tile` first (preserving exact parity when lead actor is domain-compatible).
// 2. If unreachable (or if lead actor is absent in a fogged sector), scans same-sector `visible_enemies`
//    (including virtual determinized ghost actors via `route_virtual`).
// 3. Optionally scans adjacent-sector `visible_enemies` within reach bound for sector-border targets.
ReachableActor pick_reachable_enemy(const CombatSnapshot& board, ReachabilityCache& reach_cache,
                                    const AbstractSectorState& s, int dst_tile, bool calibrated, int horizon,
                                    const AbstractTheaterWorld* border_world) {
    if (dst_tile < 0 || dst_tile >= board.grid.tile_count()) return {};
    if (s.lead_enemy_unit_id != 0 && s.lead_enemy_tile >= 0) {
        const int lead_eta = reach_cache.route_attack(s.lead_enemy_tile, dst_tile).turns;
        if (lead_eta < 99) {
            return {s.lead_enemy_unit_id, s.lead_enemy_tile, s.lead_enemy_strength, lead_eta, false};
        }
    }
    if (!calibrated) return {};
    auto scan = [&](const std::vector<SectorActor>& pool, int skip_tile, ReachableActor& best) {
        for (const auto& actor : pool) {
            if (actor.id == 0 || actor.tile < 0 || (!actor.is_virtual && actor.tile == skip_tile)) continue;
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
                        actor.movement, actor.transported, actor.min_range, actor.max_range};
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

std::vector<SimulatedReaction> enumerate_and_simulate_opponent_reactions(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country, ReachabilityCache& reach_cache,
    const AbstractTheaterWorld& post_action, int post_action_eval, const CombatCountrySnapshot& nation,
    const JointSearchConfig& config, int& nodes_evaluated) {
    const bool calibrated = !post_action.legacy_eval;
    const bool bayes = post_action.use_bayesian_eval && !post_action.legacy_eval;
    std::vector<SimulatedReaction> sims;

    auto snapshot_pre_reaction = [](AbstractSectorState& sec_st) {
        sec_st.pre_reaction_own_strength = sec_st.own_strength;
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            sec_st.sim_subfronts[static_cast<std::size_t>(k)].pre_reaction_own_strength =
                sec_st.sim_subfronts[static_cast<std::size_t>(k)].state.own_strength;
        }
    };

    auto refresh_sector_bayes = [](AbstractSectorState& sec_st, int sf_idx) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        const int idx = std::clamp(sf_idx, 0, n_sf - 1);
        auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(idx)];
        const int other_foe =
            (n_sf == 2) ? sec_st.sim_subfronts[static_cast<std::size_t>(1 - idx)].state.enemy_strength : 0;
        const int march_turns = std::max(1, (ssf.state.best_target_distance + 2) / 3);
        update_subfront_bayesian(ssf, n_sf, other_foe, march_turns, false, false, false);
        sync_sector_totals_from_subfronts(sec_st);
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
        const int n_sf = std::clamp(s.subfront_count, 1, 2);
        const int pri_idx = std::clamp(s.primary_subfront, 0, n_sf - 1);
        const auto& pri_ro = s.sim_subfronts[static_cast<std::size_t>(pri_idx)];

        // Reaction A: Exploit thinned flank / counterattack against exposed home or outnumbered sector/sub-front.
        const bool subfront_outnumbered =
            bayes && pri_ro.state.enemy_strength > 0 &&
            static_cast<std::int64_t>(pri_ro.state.enemy_strength) * 5 >
                static_cast<std::int64_t>(pri_ro.state.own_strength) * 2;
        if (s.enemy_strength > 0 &&
            (static_cast<std::int64_t>(s.enemy_strength) * 5 > static_cast<std::int64_t>(s.own_strength) * 2 ||
             s.home_thinned_amount > 0 || subfront_outnumbered)) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            const std::string kind = s.home_thinned_amount > 0 ? "exploit_thinned_flank" : "counterattack";
            const int dst_tile = s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile;
            const auto actor = pick_reachable_enemy(board, reach_cache, s, dst_tile, calibrated,
                                                    config.reserve_reach_turns, nullptr);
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
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                const int drop = std::max(0, post_action_eval - eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, dst_tile, kind, actor.id, actor.tile, dst_tile, eta},
                    std::move(w), eval, actor});
            }
        }

        // Reaction B: Interdict extended supply line behind advancing or stressed column.
        if ((s.mission == FrontMission::advance || s.supply_health < 85) && s.enemy_strength >= 80) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            const int link_tile = s.interrupted_link_tile >= 0
                                      ? s.interrupted_link_tile
                                      : (s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile);
            const auto actor = pick_reachable_enemy(board, reach_cache, s, link_tile, calibrated,
                                                    config.reserve_reach_turns, nullptr);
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
                        auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                        if (!well_supplied_core && actor.eta <= 2) pri.supply_cut = true;
                        const int sup_drop = ((well_supplied_core ? 10 : 22) * eta_pct) / 100;
                        pri.state.supply_health = std::max(10, pri.state.supply_health - sup_drop);
                        const int loss_pct = ((well_supplied_core ? 4 : 9) * eta_pct) / 100;
                        pri.state.own_strength =
                            static_cast<int>((static_cast<std::int64_t>(pri.state.own_strength) * (100 - loss_pct)) / 100LL);
                        refresh_sector_bayes(*tgt, pri_idx);
                    }
                } else {
                    if (!well_supplied_core) tgt->supply_cut = true;
                    tgt->supply_health = std::max(10, tgt->supply_health - (well_supplied_core ? 14 : 28));
                    tgt->own_strength = static_cast<int>(
                        (static_cast<std::int64_t>(tgt->own_strength) * (well_supplied_core ? 92LL : 85LL)) / 100LL);
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                const int drop = std::max(0, post_action_eval - eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, link_tile, "cut_supply", actor.id, actor.tile, link_tile, actor.eta},
                    std::move(w), eval, actor});
            }
        }

        // Reaction C: Shift enemy theater reserves to block an ongoing offensive objective.
        if (s.enemy_strength > 0 && s.mission == FrontMission::advance &&
            (s.target_captured || (bayes && pri_ro.p_siege_capture >= 0.35f))) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            snapshot_pre_reaction(*tgt);

            ReachableActor donor{};
            int donor_sec_id = -1;
            int donor_transferred = 0;

            // Opponent reinforcement draws down enemy reserves in another sector if one exists.
            for (auto& other : w.sectors) {
                if (!other.player_owned && other.sector != s.sector && other.enemy_strength > 80) {
                    const auto candidate = pick_reachable_enemy(board, reach_cache, other, s.target_tile, calibrated,
                                                                config.reserve_reach_turns, nullptr);
                    if (candidate.id != 0 && candidate.eta < 99) {
                        const int strength = std::min(other.enemy_strength, candidate.strength);
                        other.enemy_strength -= strength;
                        tgt->enemy_strength = sat_add_int(tgt->enemy_strength, strength);
                        donor = candidate;
                        donor_sec_id = other.sector;
                        donor_transferred = strength;
                        break;
                    }
                }
            }
            if (donor.id == 0) {
                donor = pick_reachable_enemy(board, reach_cache, s, s.target_tile, calibrated,
                                             config.reserve_reach_turns, nullptr);
            }
            if (bayes) {
                if (donor.id != 0 && donor.eta < 99) {
                    const int eta_pct = donor.eta <= 1 ? 100 : (donor.eta == 2 ? 70 : (donor.eta == 3 ? 45 : 25));
                    if (donor_sec_id >= 0 && donor_transferred > 0) {
                        const int eff_xfer =
                            static_cast<int>((static_cast<std::int64_t>(donor_transferred) * eta_pct) / 100LL);
                        if (auto* donor_sec = w.find(donor_sec_id)) {
                            const int dpri = std::clamp(donor_sec->primary_subfront, 0,
                                                        std::clamp(donor_sec->subfront_count, 1, 2) - 1);
                            donor_sec->sim_subfronts[static_cast<std::size_t>(dpri)].state.enemy_strength = std::max(
                                0, donor_sec->sim_subfronts[static_cast<std::size_t>(dpri)].state.enemy_strength -
                                       eff_xfer);
                            refresh_sector_bayes(*donor_sec, dpri);
                        }
                        auto& pri_dst = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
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
                }
            } else {
                if ((static_cast<std::int64_t>(tgt->own_strength) + tgt->commander_attack_mod * 2) * 2 <
                    static_cast<std::int64_t>(tgt->enemy_strength) * 5) {
                    tgt->target_captured = false;
                    tgt->own_strength = static_cast<int>((static_cast<std::int64_t>(tgt->own_strength) * 85LL) / 100LL);
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            const int drop = std::max(0, post_action_eval - eval);
            if (donor.id && donor.eta < 99) sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, s.target_tile, "reinforce_defense", donor.id, donor.tile,
                                 s.target_tile, donor.eta},
                std::move(w), eval, donor});
        }

        // Reaction D: Envelop exposed salient when advancing under low reconnaissance confidence (< 80).
        if (s.mission == FrontMission::advance && s.intel_confidence < 80 &&
            (s.enemy_strength >= 60 || (calibrated && s.target_unobserved_prior >= 50)) &&
            nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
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
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            const int drop = std::max(0, post_action_eval - eval);
            const int dst_tile = s.target_tile >= 0 ? s.target_tile : s.key_city_tile;
            auto actor = pick_reachable_enemy(board, reach_cache, s, dst_tile, calibrated,
                                              config.reserve_reach_turns, nullptr);
            if (!w.sampled && calibrated && (actor.id == 0 || actor.eta >= 99) && dst_tile >= 0 &&
                dst_tile < board.grid.tile_count() && board.tiles[dst_tile].construction && s.target_unobserved_prior >= 50) {
                const int ghost_owner = board.tiles[dst_tile].country.value_or(-1);
                actor = ReachableActor{kSyntheticGhostBit | static_cast<std::uint64_t>(dst_tile), dst_tile,
                                       s.target_unobserved_prior, 1, true, ghost_owner, ArmyCategory::infantry, 6,
                                       false};
            }
            if (!actor.id || actor.eta >= 99) continue;
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, dst_tile, "envelop_exposed_salient", actor.id, actor.tile, dst_tile,
                                 actor.eta},
                std::move(w), eval, actor});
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
    return sims;
}

CounteractionOutcome simulate_best_friendly_counteraction(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country, ReachabilityCache& reach_cache,
    const SimulatedReaction& reaction, const CombatCountrySnapshot& nation, const JointSearchConfig& config,
    int& nodes_evaluated, std::vector<CounteractionOutcome>* alternatives) {
    const int sec_id = reaction.response.target_sector;
    const auto* sec = reaction.world.find(sec_id);
    const int default_to = sec ? (sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile) : -1;
    CounteractionOutcome best{"hold_line", reaction.world, reaction.post_reaction_eval,
                              sec ? sec->lead_own_unit_id : 0, sec ? sec->lead_own_tile : -1, sec ? sec->lead_own_tile : -1, 1};
    if (alternatives) alternatives->push_back(best);
    auto consider = [&](CounteractionOutcome option) {
        if (alternatives) alternatives->push_back(option);
        if (option.post_counter_eval > best.post_counter_eval) best = std::move(option);
    };
    if (!sec) return best;

    const bool calibrated = !reaction.world.legacy_eval;
    const bool bayes = reaction.world.use_bayesian_eval && !reaction.world.legacy_eval;
    const int sec_pri_idx = std::clamp(sec->primary_subfront, 0, std::clamp(sec->subfront_count, 1, 2) - 1);

    auto refresh_sector_bayes = [](AbstractSectorState& sec_st, int sf_idx) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        const int idx = std::clamp(sf_idx, 0, n_sf - 1);
        auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(idx)];
        const int other_foe =
            (n_sf == 2) ? sec_st.sim_subfronts[static_cast<std::size_t>(1 - idx)].state.enemy_strength : 0;
        const int march_turns = std::max(1, (ssf.state.best_target_distance + 2) / 3);
        update_subfront_bayesian(ssf, n_sf, other_foe, march_turns, false, false, false);
        sync_sector_totals_from_subfronts(sec_st);
    };

    // Counter 1: Commit available uncommitted operational reserves from another safe AI sector
    // (never double-counting units already fighting in `sec_id`; always debits donor `own_strength`).
    {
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
                    picked_strength = board.tiles[cand_sec.best_uncommitted_tile].unit->strength;
                    picked_cat = defs.armies.at(board.tiles[cand_sec.best_uncommitted_tile].unit->definition_index).category;
                    picked_eta = eta;
                }
            }
            if (picked_tile < 0 && calibrated && default_to >= 0) {
                for (const auto& res : cand_sec.uncommitted_reserves) {
                    if (res.tile < 0 || res.tile == cand_sec.best_uncommitted_tile || !board.tiles[res.tile].unit) continue;
                    if (board.grid.distance(res.tile, default_to) > res.movement * config.reserve_reach_turns + 1) continue;
                    const int eta = reach_cache.route(res.tile, default_to).turns;
                    if (eta < 99 && (picked_tile < 0 || res.strength > picked_strength ||
                                     (res.strength == picked_strength && eta < picked_eta))) {
                        picked_id = res.id;
                        picked_tile = res.tile;
                        picked_strength = res.strength;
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
        if (available_pool > 0 && donor_sector >= 0 && nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = reaction.world;
            if (auto* src = w.find(donor_sector)) {
                src->own_strength = std::max(0, src->own_strength - available_pool);
                src->uncommitted_reserve_strength = std::max(0, src->uncommitted_reserve_strength - available_pool);
                if (bayes) {
                    const int dsf = resolve_subfront_for_tile(board, w, *src, donor_from_tile);
                    auto& src_ssf = src->sim_subfronts[static_cast<std::size_t>(dsf)];
                    src_ssf.state.own_strength = std::max(0, src_ssf.state.own_strength - available_pool);
                    src_ssf.initial_own_strength = std::max(0, src_ssf.initial_own_strength - available_pool);
                    adjust_arms_for_reserve(src_ssf.state.own_arms, donor_cat, -available_pool);
                    refresh_sector_bayes(*src, dsf);
                }
            }
            const int dst_tile = sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile;
            const int eta = donor_eta < 99 ? donor_eta : reach_cache.route(donor_from_tile, dst_tile).turns;
            if (auto* tgt = w.find(sec_id)) {
                const int eta_factor = std::max(45, 78 - 12 * (eta - 1));
                const int add_str = static_cast<int>((static_cast<std::int64_t>(available_pool) * eta_factor) / 100LL);
                if (bayes) {
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                    pri.state.own_strength = sat_add_int(pri.state.own_strength, add_str);
                    pri.initial_own_strength = sat_add_int(pri.initial_own_strength, add_str);
                    pri.state.geometry.flank_exposure_pct = std::max(0, pri.state.geometry.flank_exposure_pct - 15);
                    adjust_arms_for_reserve(pri.state.own_arms, donor_cat, add_str);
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
            const auto& geom = pri_ro.state.geometry;
            const bool real_rear_depth =
                geom.strategic_depth_hexes >= 2 && geom.fallback_corridor_width >= 2 && geom.depth_fallback_tile >= 0;
            const bool pressured = !pri_ro.key_city_held || pri_ro.p_front_hold < 0.50f ||
                                   static_cast<std::int64_t>(pri_ro.state.own_strength) * 3 <
                                       static_cast<std::int64_t>(pri_ro.state.enemy_strength) * 2;
            if (real_rear_depth && pressured && nodes_evaluated < config.max_node_budget) {
                ++nodes_evaluated;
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
            sec->depth_fallback_value > 0 && nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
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
        if (sec->supply_cut && nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = reaction.world;
            if (auto* tgt = w.find(sec_id)) {
                if (static_cast<std::int64_t>(tgt->own_strength) + tgt->uncommitted_reserve_strength >=
                    tgt->enemy_strength / 2) {
                    if (bayes) {
                        auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                        pri.supply_cut = false;
                        pri.state.supply_health = std::min(100, pri.state.supply_health + 22);
                        refresh_sector_bayes(*tgt, sec_pri_idx);
                    } else {
                        tgt->supply_cut = false;
                        tgt->supply_health = std::min(100, tgt->supply_health + 22);
                    }
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (alternatives || eval > best.post_counter_eval) {
                const int link_to = sec->interrupted_link_tile >= 0 ? sec->interrupted_link_tile : default_to;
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
    if (reaction.response.kind == "reinforce_defense" && nodes_evaluated < config.max_node_budget) {
        ++nodes_evaluated;
        AbstractTheaterWorld w = reaction.world;
        bool exploited = false;
        std::uint64_t push_unit = 0;
        int push_from = -1;
        int push_to = -1;
        int push_eta = 1;
        for (auto& other : w.sectors) {
            if (!other.player_owned && other.sector != sec_id && other.own_strength > other.enemy_strength &&
                other.enemy_strength > 0) {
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
                        ossf.mission = FrontMission::advance;
                        refresh_sector_bayes(other, opri);
                    } else {
                        other.target_captured = true;
                    }
                    exploited = true;
                    break;
                }
            }
        }
        if (exploited) {
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (alternatives || eval > best.post_counter_eval) {
                consider(CounteractionOutcome{"counter_push", std::move(w), eval, push_unit, push_from, push_to, push_eta});
            }
        }
    }
    return best;
}


} // namespace ew4::rules::theater_search
