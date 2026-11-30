#include "rules/calibrated_combat_model.hpp"

#include <algorithm>
#include <cmath>

namespace ew4::rules {
namespace {

constexpr double kPiOver8 = 3.14159265358979323846 / 8.0;

double sigmoid_stable(double x) noexcept {
    if (x >= 0.0) {
        if (x > 500.0) return 1.0;
        const double ex = std::exp(-x);
        return 1.0 / (1.0 + ex);
    }
    if (x < -500.0) return 0.0;
    const double ex = std::exp(x);
    return ex / (1.0 + ex);
}

double dot_design(const std::array<float, kCombatDesignDim>& w,
                  const std::array<float, kCombatDesignDim>& z) noexcept {
    double sum = 0.0;
    for (std::size_t i = 0; i < kCombatDesignDim; ++i) {
        sum += static_cast<double>(w[i]) * static_cast<double>(z[i]);
    }
    return sum;
}

} // namespace

std::array<float, kCombatDesignDim> FeatureStandardizer::standardize(
    const CombatFeatureVector& fv,
    const std::array<float, kCombatFeatureCount>& mean,
    const std::array<float, kCombatFeatureCount>& stddev) noexcept {
    std::array<float, kCombatDesignDim> z{};
    z[0] = 1.0f;
    for (std::size_t i = 0; i < kCombatFeatureCount; ++i) {
        const float raw = std::isfinite(fv.x[i]) ? fv.x[i] : mean[i];
        const float sd = (std::isfinite(stddev[i]) && stddev[i] > 1e-6f) ? stddev[i] : 1.0f;
        const float mu = std::isfinite(mean[i]) ? mean[i] : 0.0f;
        const double standardized = (static_cast<double>(raw) - static_cast<double>(mu)) / static_cast<double>(sd);
        z[i + 1] = static_cast<float>(std::clamp(standardized, -12.0, 12.0));
    }
    return z;
}

double quadratic_form_chol(const std::array<float, kCombatPackedCholLen>& l_packed,
                           const std::array<float, kCombatDesignDim>& z) noexcept {
    std::array<double, kCombatDesignDim> acc{};
    std::size_t idx = 0;
    for (std::size_t r = 0; r < kCombatDesignDim; ++r) {
        const double zr = static_cast<double>(z[r]);
        for (std::size_t c = 0; c <= r; ++c) {
            acc[c] += static_cast<double>(l_packed[idx++]) * zr;
        }
    }
    double sum = 0.0;
    for (double v : acc) {
        sum += v * v;
    }
    return sum > 0.0 ? sum : 0.0;
}

LogisticPrediction BayesianLogisticHead::predict(const std::array<float, kCombatDesignDim>& z) const noexcept {
    LogisticPrediction out{};
    if (!fitted) return out;
    const double mu = dot_design(weights, z);
    const double var_a = quadratic_form_chol(cholesky_lower_packed, z);
    const double inv_t = 1.0 / std::max(1e-4, static_cast<double>(temperature));
    const double denom = std::sqrt(1.0 + kPiOver8 * var_a);
    const double p = sigmoid_stable((mu * inv_t) / denom);
    const double p_map = sigmoid_stable(mu * inv_t);
    const double logit_sd = std::sqrt(var_a);
    // Epistemic uncertainty in probability space: combines MacKay probit attenuation & local slope sigma.
    const double local_slope = std::max(0.02, p * (1.0 - p));
    const double ep_prob_sd = std::clamp(
        std::max(std::abs(p_map - p), local_slope * std::min(3.0, logit_sd * inv_t)), 0.0, 0.5);

    out.prob = static_cast<float>(std::clamp(p, 0.0, 1.0));
    out.logit_mean = static_cast<float>(mu);
    out.logit_std = static_cast<float>(logit_sd);
    out.epistemic_prob_std = static_cast<float>(ep_prob_sd);
    return out;
}

RidgePrediction BayesianRidgeHead::predict(const std::array<float, kCombatDesignDim>& z,
                                           bool clip_unit) const noexcept {
    RidgePrediction out{};
    if (!fitted) return out;
    const double raw_mu = dot_design(weights, z);
    const double clipped = clip_unit ? std::clamp(raw_mu, 0.0, 1.0) : raw_mu;
    const double ep_var = quadratic_form_chol(cholesky_lower_packed, z);
    const double nv = std::max(0.0, static_cast<double>(noise_variance));
    const double tot_var = std::max(1e-12, nv + ep_var);

    out.mean = static_cast<float>(clipped);
    out.raw_mean = static_cast<float>(raw_mu);
    out.epistemic_std = static_cast<float>(std::sqrt(ep_var));
    out.total_std = static_cast<float>(std::sqrt(tot_var));
    return out;
}

float CalibratedCombatPrediction::combined_epistemic_sigma() const noexcept {
    const double s_bin = 0.5 * (static_cast<double>(siege_epistemic_prob_std) +
                                static_cast<double>(hold_epistemic_prob_std));
    const double s_reg = 0.5 * (static_cast<double>(friendly_attrition_epistemic_std) +
                                static_cast<double>(enemy_attrition_epistemic_std));
    return static_cast<float>(std::clamp(s_bin + 0.75 * s_reg, 0.0, 1.0));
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
