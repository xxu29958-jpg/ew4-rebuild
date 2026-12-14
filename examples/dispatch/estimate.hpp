#pragma once

#include "features.hpp"
#include "relay_fit.hpp"

#include <algorithm>
#include <cmath>

namespace dispatch {

static_assert(relay_fit::schema == schema && relay_fit::features == features,
              "relay model and observation schema do not match");
static_assert(relay_fit::predictor.deadline.fitted && relay_fit::predictor.delay.fitted,
              "both relay models must be fitted");

struct Estimate {
    float on_time, delay, delay_sd, probability_sd;
    bool learned;
};

inline Estimate estimate(const Inputs& x, bool deploy) {
    const auto& model = relay_fit::predictor;
    if (deploy && std::ranges::all_of(x, [](float value) { return std::isfinite(value); })) {
        auto z = model.design(x);
        const auto p = model.deadline.predict(z);
        const auto y = model.delay.predict(z);
        if (std::isfinite(p.prob) && std::isfinite(y.mean) && std::isfinite(y.total_std) &&
            std::isfinite(p.epistemic_prob_std))
            return {p.prob, y.mean, y.total_std, p.epistemic_prob_std, true};
    }
    constexpr std::array<float, 4> prior{.35f, .7f, .9f, 1.f};
    const int slack = std::isfinite(x[0]) ? int(std::clamp(x[0], 0.f, 3.f)) : 0;
    return {prior[slack], 1.f / 3, .3f, .1f, false};
}

inline constexpr std::string_view model_sha256 = RELAY_MODEL_SHA256;

} // namespace dispatch
