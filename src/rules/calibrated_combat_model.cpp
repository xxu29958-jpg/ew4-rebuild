#include "algorithms/forecast.hpp"
#include "rules/calibrated_combat_model.hpp"

#include <algorithm>
#include <cmath>

namespace ew4::rules {

std::array<float, kCombatDesignDim> FeatureStandardizer::standardize(
    const CombatFeatureVector& fv,
    const std::array<float, kCombatFeatureCount>& mean,
    const std::array<float, kCombatFeatureCount>& stddev) noexcept {
    return algorithms::standardize(fv.x, mean, stddev);
}

double quadratic_form_chol(const std::array<float, kCombatPackedCholLen>& l_packed,
                           const std::array<float, kCombatDesignDim>& z) noexcept {
    return algorithms::quadratic_form_chol(l_packed, z);
}

namespace {

float front_uncertainty(float capture, float hold, float friendly_loss, float opposing_loss) noexcept {
    return algorithms::combined_uncertainty(capture, hold, friendly_loss, opposing_loss, 0.75);
}

} // namespace

SubfrontPrediction CalibratedCombatModel::predict_subfront(const CombatFeatureVector& fv) const noexcept {
    const auto z = FeatureStandardizer::standardize(fv, feature_mean, feature_std);
    // Even when the mean is gated by the mission, every uncertainty
    // here still enters the joint estimate.
    const auto capture = siege_capture.predict(z);
    const auto hold = front_hold.predict(z);
    const auto friendly = friendly_attrition.predict(z);
    const auto opposing = enemy_attrition.predict(z);
    return {capture.prob, hold.prob, friendly.mean, opposing.mean,
            front_uncertainty(capture.epistemic_prob_std, hold.epistemic_prob_std,
                              friendly.epistemic_std, opposing.epistemic_std)};
}

UrgencyPrediction CalibratedCombatModel::predict_urgency(const CombatFeatureVector& fv) const noexcept {
    const auto z = FeatureStandardizer::standardize(fv, feature_mean, feature_std);
    return {siege_capture.predict(z).prob, friendly_attrition.predict_mean(z)};
}

RidgePrediction CalibratedCombatModel::predict_withdrawal(const CombatFeatureVector& fv) const noexcept {
    const auto z = FeatureStandardizer::standardize(fv, feature_mean, feature_std);
    return withdrawal_survival.predict(z);
}

float CalibratedCombatPrediction::combined_epistemic_sigma() const noexcept {
    return front_uncertainty(siege_epistemic_prob_std, hold_epistemic_prob_std,
                             friendly_attrition_epistemic_std, enemy_attrition_epistemic_std);
}

CalibratedCombatPrediction CalibratedCombatModel::predict_all(const CombatFeatureVector& fv) const noexcept {
    const auto z = FeatureStandardizer::standardize(fv, feature_mean, feature_std);
    CalibratedCombatPrediction pred{};

    const auto sc = siege_capture.predict(z);
    pred.p_siege_capture = sc.prob;
    pred.siege_logit_std = sc.logit_std;
    pred.siege_epistemic_prob_std = sc.epistemic_prob_std;

    const auto fh = front_hold.predict(z);
    pred.p_front_hold = fh.prob;
    pred.hold_logit_std = fh.logit_std;
    pred.hold_epistemic_prob_std = fh.epistemic_prob_std;

    const auto fa = friendly_attrition.predict(z, true);
    pred.friendly_attrition_mean = fa.mean;
    pred.friendly_attrition_epistemic_std = fa.epistemic_std;
    pred.friendly_attrition_total_std = fa.total_std;

    const auto ea = enemy_attrition.predict(z, true);
    pred.enemy_attrition_mean = ea.mean;
    pred.enemy_attrition_epistemic_std = ea.epistemic_std;
    pred.enemy_attrition_total_std = ea.total_std;

    const auto ws = withdrawal_survival.predict(z, true);
    pred.withdrawal_survival_mean = ws.mean;
    pred.withdrawal_survival_epistemic_std = ws.epistemic_std;
    pred.withdrawal_survival_total_std = ws.total_std;

    return pred;
}

void populate_default_calibrated_combat_model(CalibratedCombatModel& model) noexcept {
#include "rules/calibrated_combat_weights.inl"
}

const CalibratedCombatModel& default_calibrated_combat_model() noexcept {
    static const CalibratedCombatModel kModel = []() {
        CalibratedCombatModel m{};
        populate_default_calibrated_combat_model(m);
        return m;
    }();
    return kModel;
}

} // namespace ew4::rules
