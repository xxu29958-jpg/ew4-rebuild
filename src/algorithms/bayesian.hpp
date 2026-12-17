#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ew4::algorithms {

// Dim includes the leading intercept. Store L in row-major lower-triangle order.
template<std::size_t Dim>
inline constexpr std::size_t packed_size = Dim * (Dim + 1) / 2;

namespace detail {
inline double sigmoid_stable(double x) noexcept {
    if (x >= 0.0) {
        if (x > 500.0) return 1.0;
        const double ex = std::exp(-x);
        return 1.0 / (1.0 + ex);
    }
    if (x < -500.0) return 0.0;
    const double ex = std::exp(x);
    return ex / (1.0 + ex);
}

template<std::size_t Dim>
double dot_design(const std::array<float, Dim>& w,
                  const std::array<float, Dim>& z) noexcept {
    double sum = 0.0;
    for (std::size_t i = 0; i < Dim; ++i) {
        sum += static_cast<double>(w[i]) * static_cast<double>(z[i]);
    }
    return sum;
}
} // namespace detail

// Apply the production float32 transform after training on the unmodified data.
// Missing inputs use the fitted mean. Very small scales use unit variance at inference.
template<std::size_t Features>
std::array<float, Features + 1> standardize(
    const std::array<float, Features>& values,
    const std::array<float, Features>& mean,
    const std::array<float, Features>& stddev) noexcept {
    std::array<float, Features + 1> z{};
    z[0] = 1.0f;
    for (std::size_t i = 0; i < Features; ++i) {
        const float raw = std::isfinite(values[i]) ? values[i] : mean[i];
        const float sd = (std::isfinite(stddev[i]) && stddev[i] > 1e-6f) ? stddev[i] : 1.0f;
        const float mu = std::isfinite(mean[i]) ? mean[i] : 0.0f;
        const double standardized = (static_cast<double>(raw) - static_cast<double>(mu)) / static_cast<double>(sd);
        z[i + 1] = static_cast<float>(std::clamp(standardized, -12.0, 12.0));
    }
    return z;
}

// ||L^T z||^2 = z^T (L L^T) z. Keep the multiply and accumulation order stable.
template<std::size_t Dim>
double quadratic_form_chol(const std::array<float, packed_size<Dim>>& l_packed,
                           const std::array<float, Dim>& z) noexcept {
    std::array<double, Dim> acc{};
    std::size_t idx = 0;
    for (std::size_t r = 0; r < Dim; ++r) {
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

struct LogisticPrediction {
    float prob = 0.5f;
    float logit_mean = 0.0f;
    float logit_std = 0.0f;
    float epistemic_prob_std = 0.0f;
};

template<std::size_t Dim>
struct BayesianLogisticHead {
    bool fitted = false;
    float temperature = 1.0f;
    float l2_lambda = 1.0f;
    std::array<float, Dim> weights{};
    std::array<float, packed_size<Dim>> cholesky_lower_packed{};

    LogisticPrediction predict(const std::array<float, Dim>& z) const noexcept;
};

template<std::size_t Dim>
LogisticPrediction BayesianLogisticHead<Dim>::predict(const std::array<float, Dim>& z) const noexcept {
    LogisticPrediction out{};
    if (!fitted) return out;
    const double mu = detail::dot_design(weights, z);
    const double var_a = quadratic_form_chol(cholesky_lower_packed, z);
    const double inv_t = 1.0 / std::max(1e-4, static_cast<double>(temperature));
    constexpr double kPiOver8 = 3.14159265358979323846 / 8.0;
    const double denom = std::sqrt(1.0 + kPiOver8 * var_a);
    const double p = detail::sigmoid_stable((mu * inv_t) / denom);
    const double p_map = detail::sigmoid_stable(mu * inv_t);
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

struct RidgePrediction {
    float mean = 0.0f;
    float raw_mean = 0.0f;
    float epistemic_std = 0.0f;
    float total_std = 0.2f;
};

template<std::size_t Dim>
struct BayesianRidgeHead {
    bool fitted = false;
    float noise_variance = 0.04f;
    float alpha = 1.0f;
    float beta = 25.0f;
    std::array<float, Dim> weights{};
    std::array<float, packed_size<Dim>> cholesky_lower_packed{};

    // In the linear model only the uncertainty needs a covariance
    // product. This shortcut would not preserve a logistic probability.
    float predict_mean(const std::array<float, Dim>& z, bool clip_unit = true) const noexcept {
        if (!fitted) return RidgePrediction{}.mean;
        return response_mean(detail::dot_design(weights, z), clip_unit);
    }

    RidgePrediction predict(const std::array<float, Dim>& z, bool clip_unit = true) const noexcept;

private:
    static float response_mean(double raw, bool clip_unit) noexcept {
        return static_cast<float>(clip_unit ? std::clamp(raw, 0.0, 1.0) : raw);
    }
};

template<std::size_t Dim>
RidgePrediction BayesianRidgeHead<Dim>::predict(const std::array<float, Dim>& z,
                                                bool clip_unit) const noexcept {
    RidgePrediction out{};
    if (!fitted) return out;
    const double raw_mu = detail::dot_design(weights, z);
    const double ep_var = quadratic_form_chol(cholesky_lower_packed, z);
    const double nv = std::max(0.0, static_cast<double>(noise_variance));
    const double tot_var = std::max(1e-12, nv + ep_var);

    out.mean = response_mean(raw_mu, clip_unit);
    out.raw_mean = static_cast<float>(raw_mu);
    out.epistemic_std = static_cast<float>(std::sqrt(ep_var));
    out.total_std = static_cast<float>(std::sqrt(tot_var));
    return out;
}

} // namespace ew4::algorithms
