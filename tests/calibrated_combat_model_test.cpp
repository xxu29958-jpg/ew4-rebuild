#include "rules/calibrated_combat_model.hpp"
#include "combat_harvest.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_forward_internal.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace ew4::rules;

void expect(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_requested_heads() {
    const auto bits = [](float v) { return std::bit_cast<std::uint32_t>(v); };
    const auto check = [&](const CalibratedCombatModel& model, const CombatFeatureVector& features) {
        const auto full = model.predict_all(features);
        const auto active = model.predict_subfront(features);
        const auto urgency = model.predict_urgency(features);
        const auto retreat = model.predict_withdrawal(features);
        expect(bits(active.p_front_hold) == bits(full.p_front_hold) &&
               bits(active.p_siege_capture) == bits(full.p_siege_capture) &&
               bits(active.friendly_attrition_mean) == bits(full.friendly_attrition_mean) &&
               bits(active.enemy_attrition_mean) == bits(full.enemy_attrition_mean) &&
               bits(active.predictive_sigma) == bits(full.combined_epistemic_sigma()),
               "Projection dropped an active mean or a risk contribution");
        expect(bits(urgency.p_siege_capture) == bits(full.p_siege_capture) &&
               bits(urgency.friendly_attrition_mean) == bits(full.friendly_attrition_mean),
               "Urgency must preserve the calibrated probability and the clipped mean");
        expect(bits(retreat.mean) == bits(full.withdrawal_survival_mean) &&
               bits(retreat.epistemic_std) == bits(full.withdrawal_survival_epistemic_std) &&
               bits(retreat.total_std) == bits(full.withdrawal_survival_total_std),
               "Withdrawal projected a different survival or uncertainty");
    };
    std::uint32_t seed=39467;
    const auto& fitted=default_calibrated_combat_model();
    auto part=fitted;
    for (int mask=0; mask<32; ++mask) {
        part.siege_capture.fitted=(mask & 1)!=0;
        part.front_hold.fitted=(mask & 2)!=0;
        part.friendly_attrition.fitted=(mask & 4)!=0;
        part.enemy_attrition.fitted=(mask & 8)!=0;
        part.withdrawal_survival.fitted=(mask & 16)!=0;
        for (int sample=0; sample<64; ++sample) {
            CombatFeatureVector features{};
            for (auto& v : features.x) {
                seed=seed*1664525u+1013904223u;
                v=static_cast<float>(static_cast<int>(seed>>16)-32768)/4096.f;
                if (sample==0) v=std::numeric_limits<float>::quiet_NaN();
                if (sample==1) v=std::numeric_limits<float>::infinity();
                if (sample==2) v=(seed&1u)?1.e20f:-1.e20f;
                if (sample==3) v=0.f;
            }
            check(part, features);
        }
    }
    // The logistic probability itself depends on covariance. A ridge
    // mean-only shortcut must never be carried over to this call.
    CalibratedCombatModel witness{};
    witness.siege_capture.fitted=true;
    witness.siege_capture.weights[0]=1.f;
    const auto base=witness.predict_urgency({}).p_siege_capture;
    witness.siege_capture.cholesky_lower_packed[0]=3.f;
    expect(witness.predict_urgency({}).p_siege_capture<base,
           "A less certain positive logit must still be attenuated");
    check(witness,{});
}

void test_counterfactual_binding() {
    using ew4::harvest::intervention;
    SubFrontFeatureSample sample{};
    sample.sector = 3;
    sample.target_tile = 42;
    sample.key_city_tile = 44;
    sample.depth_fallback_tile = 56;
    sample.primary_subfront = 1;
    sample.subfront_index = 0;
    sample.mission = FrontMission::advance;
    expect(!intervention(sample, sample.mission, 7), "Coincidental mission on the secondary axis");
    sample.subfront_index = 1;
    auto assigned = intervention(sample, sample.mission, 7);
    expect(assigned && assigned->target == 42 && assigned->sector == 3 && assigned->priority == 90 &&
               assigned->committed_round == 7 && assigned->reviewed_round == 7, "Wrong primary commitment");
    bool refused = false;
    try {
        (void)intervention(sample, FrontMission::defend, 7);
    } catch (const std::logic_error&) {
        refused = true;
    }
    expect(refused, "Do not relabel a sample");
    sample.subfront_index = sample.primary_subfront = 0;
    sample.mission = FrontMission::defend;
    expect(intervention(sample, sample.mission, 7).value().target == 44, "Defend target");
    sample.mission = FrontMission::regroup;
    expect(intervention(sample, sample.mission, 7).value().target == 56, "Regroup target");
    sample.depth_fallback_tile = -1;
    expect(intervention(sample, sample.mission, 7).value().target == 44, "Regroup fallback");
}

// The two subfronts are simultaneous. Updating either one first must not
// let the other one see casualties from the very interval being predicted.
void test_same_interval() {
    using namespace theater_search;
    auto roll = [](bool reverse, bool snapshot) {
        AbstractSectorState s;
        s.subfront_count = 2;
        for (int k = 0; k < 2; ++k) {
            auto& v = s.sim_subfronts[k];
            v.mission = FrontMission::advance;
            v.state.key_city_tile = k + 5;
            v.state.target_tile = k + 1;
            v.state.enemy_strength = v.state.enemy_arms.inf_strength = v.initial_enemy_strength = 164 + 60 * k;
            v.state.own_strength = v.state.own_arms.inf_strength = 220 - 50 * k;
        }
        for (int pass = 0; pass < 2; ++pass) {
            const int k = reverse ? 1 - pass : pass;
            auto& v = s.sim_subfronts[k];
            const auto& peer = s.sim_subfronts[1 - k];
            const int pressure = opening_peer_pressure(s, k, snapshot);
            if (snapshot) expect(pressure == 164 + 60 * (1 - k), "mixed forecast intervals");
            else expect(pressure == peer.state.enemy_strength, "response needs current pressure");
            update_subfront_bayesian(v, 2, pressure, 2, false, false, true);
        }
        sync_sector_totals_from_subfronts(s);
        return s;
    };
    const auto current = roll(false, true);
    expect(current == roll(true, true), "a label cannot grant a first move");
    expect(roll(false, false) != roll(true, false), "fixture must catch the sequential leak");
    expect(opening_peer_pressure(AbstractSectorState{}, 0, true) == 0, "no peer");
}

void test_order_context() {
    using namespace theater_search;
    AbstractSectorState s;
    s.mission = FrontMission::advance;
    s.order_stalled = true;
    s.order_naval_barrier = true;
    s.order_march_turns = 6;
    s.subfront_count = 2;
    s.primary_subfront = 1;
    auto& line = s.sim_subfronts[1];
    line.mission = s.mission;
    line.state.target_tile = s.target_tile = 4;
    line.state.best_target_distance = 2;
    line.state.own_strength = line.state.own_arms.navy_strength = 250;
    line.state.enemy_strength = 110;
    line.state.attack_target_value = 88;
    s.sim_subfronts[0].initial_enemy_strength = 240;
    s.sim_subfronts[0].state.enemy_strength = 93;
    auto check = [&](int turns, bool naval, bool stalled) {
        auto expected = line;
        update_subfront_bayesian(expected, 2, 93, turns, naval, stalled, false);
        const auto before = line.state;
        refresh_sector_bayes(s, 1);
        expect(line == expected && before == line.state, "wrong context or duplicate attrition");
    };
    check(6, true, true);
    const float restricted = line.p_siege_capture;
    check(6, true, true);
    CombatSnapshot b;
    b.grid = {5, 1};
    b.tiles.resize(5);
    for (auto& t : b.tiles) { t.active = true; t.terrain_id = 0; }
    shift_landing_force(b, s, 20);
    check(6, false, true);
    expect(line.p_siege_capture > restricted && s.land_own_strength == 20, "real arrival must relax the barrier");
    s.order_stalled = false;
    const auto previous = line.p_siege_capture;
    check(6, false, false);
    expect(line.p_siege_capture > previous, "old stall must be a live constraint");
    shift_landing_force(b, s, -20);
    check(6, true, false);
    b.tiles[3].terrain_id = 1;
    expect(!inland_target(b, 4) && !inland_target(b, 3) && !inland_target(b, -1), "coast and invalid targets");
    b.tiles[3].active = false;
    expect(inland_target(b, 4), "inactive sea neighbor");
    s.order_stalled = true;
    line.state.target_tile = 0;
    check(1, false, false);
    line.state.target_tile = 4;
    line.mission = FrontMission::defend;
    check(1, false, false);
    line.mission = FrontMission::advance;
    s.order_march_turns = 0;
    check(1, false, false);
    s.order_march_turns = 6;
    s.primary_subfront = 0;
    check(1, false, false);
}

void test_low_hold_interval() {
    theater_search::SimSubFront s{};
    auto& v = s.state;
    s.mission = FrontMission::advance;
    v.own_strength = v.own_arms.inf_strength = 14;
    v.enemy_strength = v.enemy_arms.inf_strength = 6200;
    v.own_units = 1;
    v.enemy_units = 62;
    v.own_arms.avg_health_permille = 120;
    v.key_city_tile = 3;
    v.target_tile = 4;
    v.key_city_value = 190;
    v.attack_target_value = 140;
    v.city_threatened = true;
    const auto features = build_subfront_combat_features(v, s.mission, 0, 0, 1, false, 0, 1, 0, 0);
    const auto prediction = default_calibrated_combat_model().predict_all(features);
    expect(prediction.p_front_hold < .04f, "low hold fixture no longer reaches the interval boundary");
    theater_search::update_subfront_bayesian(s, 1, 0, 1, false, true, true);
    expect(s.p_front_hold == .04f && !s.key_city_held, "pressure correction must keep the original floor");
}

void test_packed_cholesky_quadratic_form() {
    // Construct deterministic non-trivial lower-triangular L (27x27) and compare
    // quadratic_form_chol(L_packed, z) against explicit dense ||L^T z||^2.
    std::array<std::array<double, kCombatDesignDim>, kCombatDesignDim> L{};
    std::array<float, kCombatPackedCholLen> packed{};
    std::size_t idx = 0;
    for (std::size_t r = 0; r < kCombatDesignDim; ++r) {
        for (std::size_t c = 0; c <= r; ++c) {
            const float val = (r == c) ? (0.12f + 0.005f * static_cast<float>(r))
                                       : (0.01f * static_cast<float>(((r + c) % 5) - 2));
            L[r][c] = static_cast<double>(val);
            packed[idx++] = val;
        }
    }
    expect(idx == kCombatPackedCholLen, "Expected exact packed lower-triangular length 378");

    std::array<float, kCombatDesignDim> z{};
    z[0] = 1.0f;
    for (std::size_t i = 1; i < kCombatDesignDim; ++i) {
        z[i] = 0.25f * static_cast<float>(static_cast<int>(i % 7) - 3);
    }

    const double qf_fast = quadratic_form_chol(packed, z);
    double qf_ref = 0.0;
    for (std::size_t c = 0; c < kCombatDesignDim; ++c) {
        double ltz = 0.0;
        for (std::size_t r = c; r < kCombatDesignDim; ++r) {
            ltz += L[r][c] * static_cast<double>(z[r]);
        }
        qf_ref += ltz * ltz;
    }
    expect(qf_fast > 0.0, "SPD Cholesky quadratic form must be strictly positive");
    expect(std::abs(qf_fast - qf_ref) < 1e-9, "Packed Cholesky quadratic form must match dense ||L^T z||^2");
}

void test_mackay_probit_and_ridge_uncertainty() {
    CalibratedCombatModel m{};
    m.schema_version = 1;
    m.feature_mean.fill(0.0f);
    m.feature_std.fill(1.0f);

    // Diagonal positive-definite covariance L_ii = 0.25 (variance 0.0625 per dimension)
    std::array<float, kCombatPackedCholLen> chol{};
    std::size_t idx = 0;
    for (std::size_t r = 0; r < kCombatDesignDim; ++r) {
        for (std::size_t c = 0; c <= r; ++c) {
            chol[idx++] = (r == c) ? 0.25f : 0.0f;
        }
    }

    m.siege_capture.fitted = true;
    m.siege_capture.temperature = 1.0f;
    m.siege_capture.weights[0] = 0.0f;
    m.siege_capture.weights[1 + kFeatLogForceRatio] = 1.2f;
    m.siege_capture.weights[1 + kFeatOwnArtillerySiege] = 0.6f;
    m.siege_capture.weights[1 + kFeatTargetFortDefense] = -0.8f;
    m.siege_capture.cholesky_lower_packed = chol;

    m.front_hold = m.siege_capture;

    m.friendly_attrition.fitted = true;
    m.friendly_attrition.noise_variance = 0.01f;
    m.friendly_attrition.weights[0] = 0.25f;
    m.friendly_attrition.weights[1 + kFeatLogForceRatio] = -0.08f;
    m.friendly_attrition.cholesky_lower_packed = chol;
    m.enemy_attrition = m.friendly_attrition;
    m.withdrawal_survival = m.friendly_attrition;
    m.withdrawal_survival.weights[0] = 0.75f;
    m.withdrawal_survival.weights[1 + kFeatStrategicDepth] = 0.10f;

    CombatFeatureVector fv_id{};
    fv_id.x[kFeatLogForceRatio] = 1.0f;
    const auto z_id = FeatureStandardizer::standardize(fv_id, m.feature_mean, m.feature_std);
    const auto pred_id = m.siege_capture.predict(z_id);

    // OOD vector: same logit mean (only f00 = 1.0 contributes to mu, other 24 coords have w=0 but large z=4.0!)
    CombatFeatureVector fv_ood = fv_id;
    for (std::size_t j = 2; j < kCombatFeatureCount; ++j) {
        if (j != kFeatOwnArtillerySiege && j != kFeatTargetFortDefense) {
            fv_ood.x[j] = 4.0f;
        }
    }
    const auto z_ood = FeatureStandardizer::standardize(fv_ood, m.feature_mean, m.feature_std);
    const auto pred_ood = m.siege_capture.predict(z_ood);

    const double p_map = 1.0 / (1.0 + std::exp(-static_cast<double>(pred_ood.logit_mean)));
    expect(pred_ood.logit_std > pred_id.logit_std * 3.0f,
           "OOD input must yield strictly higher posterior logit uncertainty");
    expect(std::abs(static_cast<double>(pred_ood.prob) - 0.5) < std::abs(p_map - 0.5),
           "MacKay probit integral must moderate OOD confidence strictly closer to 0.5 than MAP sigmoid");
    expect(std::abs(static_cast<double>(pred_ood.prob) - 0.5) < std::abs(static_cast<double>(pred_id.prob) - 0.5),
           "Higher epistemic variance at equal logit mean must shrink predicted probability toward 0.5");

    const auto r_id = m.friendly_attrition.predict(z_id, true);
    const auto r_ood = m.friendly_attrition.predict(z_ood, true);
    expect(r_ood.epistemic_std > r_id.epistemic_std * 3.0f,
           "Bayesian Ridge epistemic std must grow strictly on OOD inputs");
    expect(r_id.total_std > r_id.epistemic_std,
           "Total predictive std must exceed epistemic std when noise_variance > 0");
    const double lhs = static_cast<double>(r_id.total_std) * static_cast<double>(r_id.total_std);
    const double rhs = static_cast<double>(m.friendly_attrition.noise_variance) +
                       static_cast<double>(r_id.epistemic_std) * static_cast<double>(r_id.epistemic_std);
    expect(std::abs(lhs - rhs) < 1e-5, "Total predictive variance must equal noise_variance + epistemic_var");
}

void test_default_embedded_model_invariants() {
    const auto& model = default_calibrated_combat_model();
    expect(model.schema_version == 1, "Expected schema_version == 1");
    expect(model.siege_capture.fitted && model.front_hold.fitted && model.friendly_attrition.fitted &&
               model.enemy_attrition.fitted && model.withdrawal_survival.fitted,
           "All 5 Bayesian heads must be fitted in calibrated_combat_weights.inl");

    // 1. Finite bounds & determinism under normal and degenerate/NaN inputs.
    CombatFeatureVector fv_bad{};
    fv_bad.x.fill(std::numeric_limits<float>::quiet_NaN());
    const auto p_bad = model.predict_all(fv_bad);
    expect(std::isfinite(p_bad.p_siege_capture) && p_bad.p_siege_capture >= 0.0f && p_bad.p_siege_capture <= 1.0f,
           "NaN feature guard failed on siege_capture");
    expect(std::isfinite(p_bad.p_front_hold) && p_bad.p_front_hold >= 0.0f && p_bad.p_front_hold <= 1.0f,
           "NaN feature guard failed on front_hold");
    expect(std::isfinite(p_bad.friendly_attrition_mean) && p_bad.friendly_attrition_mean >= 0.0f &&
               p_bad.friendly_attrition_mean <= 1.0f,
           "NaN feature guard failed on friendly_attrition");
    expect(std::isfinite(p_bad.withdrawal_survival_mean) && p_bad.withdrawal_survival_mean >= 0.0f &&
               p_bad.withdrawal_survival_mean <= 1.0f,
           "NaN feature guard failed on withdrawal_survival");

    // 2. Monotonicity on force superiority + combined-arms + open terrain vs outnumbered choked fort assault.
    AbstractSubFront weak_choked{};
    weak_choked.own_strength = 120;
    weak_choked.own_units = 1;
    weak_choked.enemy_strength = 360;
    weak_choked.enemy_units = 2;
    weak_choked.supply_health = 50;
    weak_choked.intel_confidence = 50;
    weak_choked.own_arms.inf_strength = 120;
    weak_choked.own_arms.avg_health_permille = 600;
    weak_choked.geometry.corridor_chokepoint_score = 85;
    weak_choked.geometry.approach_width = 1;
    weak_choked.geometry.strategic_depth_hexes = 0;
    weak_choked.geometry.fallback_corridor_width = 0;
    weak_choked.geometry.flank_exposure_pct = 80;
    weak_choked.geometry.target_fort_level = 5;
    weak_choked.geometry.target_fort_durability_pct = 100;
    weak_choked.geometry.friendly_entrenchment_pct = 0;

    AbstractSubFront strong_open{};
    strong_open.own_strength = 480;
    strong_open.own_units = 3;
    strong_open.enemy_strength = 120;
    strong_open.enemy_units = 1;
    strong_open.supply_health = 100;
    strong_open.intel_confidence = 100;
    strong_open.own_arms.inf_strength = 200;
    strong_open.own_arms.cav_strength = 140;
    strong_open.own_arms.art_strength = 140;
    strong_open.own_arms.siege_power = 160;
    strong_open.own_arms.avg_health_permille = 1000;
    strong_open.geometry.corridor_chokepoint_score = 0;
    strong_open.geometry.approach_width = 6;
    strong_open.geometry.strategic_depth_hexes = 6;
    strong_open.geometry.fallback_corridor_width = 4;
    strong_open.geometry.flank_exposure_pct = 0;
    strong_open.geometry.target_fort_level = 1;
    strong_open.geometry.target_fort_durability_pct = 20;
    strong_open.geometry.friendly_entrenchment_pct = 75;

    const auto fv_weak =
        build_subfront_combat_features(weak_choked, FrontMission::advance, -6, -6, 5, true, 1, 2, 200, 0);
    const auto fv_strong =
        build_subfront_combat_features(strong_open, FrontMission::advance, 12, 12, 1, false, 0, 1, 0, 0);
    const auto p_weak = model.predict_all(fv_weak);
    const auto p_strong = model.predict_all(fv_strong);

    expect(p_strong.p_siege_capture > p_weak.p_siege_capture + 0.15f,
           "Strong combined-arms open assault must have strictly higher siege capture probability than weak choked assault");
    expect(p_strong.p_front_hold > p_weak.p_front_hold + 0.15f,
           "Strong entrenched front must have strictly higher hold probability than outnumbered encircled front");
    expect(p_strong.friendly_attrition_mean < p_weak.friendly_attrition_mean,
           "Strong combined-arms force must incur lower fractional attrition than outnumbered isolated force");
    expect(p_strong.enemy_attrition_mean > p_weak.enemy_attrition_mean,
           "Strong combined-arms force must inflict higher fractional enemy attrition");

    // 3. Withdrawal survival must be strictly bounded in [0, 1] and higher with open rear depth than trapped.
    const auto fv_wdr_trapped =
        build_subfront_combat_features(weak_choked, FrontMission::regroup, 0, 0, 1, true, 1, 1, 0, 0);
    const auto fv_wdr_open =
        build_subfront_combat_features(strong_open, FrontMission::regroup, 0, 0, 1, false, 0, 1, 0, 0);
    const auto p_wdr_trapped = model.predict_all(fv_wdr_trapped);
    const auto p_wdr_open = model.predict_all(fv_wdr_open);
    expect(p_wdr_trapped.withdrawal_survival_mean >= 0.0f && p_wdr_trapped.withdrawal_survival_mean <= 1.0f,
           "Withdrawal survival must lie in [0, 1]");
    expect(p_wdr_open.withdrawal_survival_mean > p_wdr_trapped.withdrawal_survival_mean,
           "Open rear depth + supply must yield higher withdrawal survival than trapped encircled withdrawal");

    // 4. Determinism check.
    const auto p_strong_2 = model.predict_all(fv_strong);
    expect(p_strong.p_siege_capture == p_strong_2.p_siege_capture &&
               p_strong.p_front_hold == p_strong_2.p_front_hold &&
               p_strong.friendly_attrition_mean == p_strong_2.friendly_attrition_mean &&
               p_strong.withdrawal_survival_mean == p_strong_2.withdrawal_survival_mean,
           "CalibratedCombatModel inference must be bit-deterministic");

    std::cout << "[PASS] calibrated_combat_model_test: p_cap(" << p_weak.p_siege_capture << " -> "
              << p_strong.p_siege_capture << "), p_hold(" << p_weak.p_front_hold << " -> " << p_strong.p_front_hold
              << "), own_attr(" << p_weak.friendly_attrition_mean << " -> " << p_strong.friendly_attrition_mean
              << "), wdr_surv(" << p_wdr_trapped.withdrawal_survival_mean << " -> "
              << p_wdr_open.withdrawal_survival_mean << ")\n";
}

} // namespace

int main() {
    try {
        test_packed_cholesky_quadratic_form();
        test_mackay_probit_and_ridge_uncertainty();
        test_default_embedded_model_invariants();
        test_same_interval();
        test_order_context();
        test_low_hold_interval();
        test_requested_heads();
        test_counterfactual_binding();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "calibrated_combat_model_test FAILED: " << e.what() << '\n';
        return 1;
    }
}
