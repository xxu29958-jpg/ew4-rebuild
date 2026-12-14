#pragma once
#include "bayesian.hpp"
#include <string_view>

namespace relay_fit {
inline constexpr std::string_view schema = "relay.1.departure";
inline constexpr std::string_view training_sha256 = "11b37ef4ac7e2364a82df16e46eeda3a470cce19cd472c4720eb6d370b70eb72";
inline constexpr std::array<std::string_view, 6> features{"slack", "minutes", "load", "jam_permille", "route_stops", "entropy_milli"};
struct Predictor {
    std::array<float, 6> means{};
    std::array<float, 6> stds{};
    ew4::algorithms::BayesianLogisticHead<7> deadline{};
    ew4::algorithms::BayesianRidgeHead<7> delay{};
    auto design(const std::array<float, 6>& raw) const noexcept {
        return ew4::algorithms::standardize(raw, means, stds);
    }
};
inline constexpr Predictor predictor = [] {
    Predictor model;
    model.means = {{
        1.2265487f, 4.1513274f, 1.5920354f, 280.81504f, 2.8159292f, 222.2f
    }};
    model.stds = {{
        1.0725883f, 2.9245865f, 0.71329245f, 413.08339f, 1.1489562f, 309.78777f
    }};
    model.deadline.fitted = true;
    model.deadline.temperature = 0.91313213f;
    model.deadline.l2_lambda = 0.1f;
    model.deadline.weights = {{
        2.8807603f, 3.0600301f, -0.50927349f, -0.65658747f, -1.5305363f, 0.095765992f,
        -0.086141772f
    }};
    model.deadline.cholesky_lower_packed = {{
        0.21116436f, 0.20470017f, 0.1194445f, -0.020665171f, 0.0072325015f, 0.22629097f,
        -0.02844963f, -0.0071398029f, -0.00012892544f, 0.10133377f, -0.074928617f, -0.034085502f,
        0.011846608f, 0.0044622677f, 0.10526393f, 0.0010492005f, 0.011827986f, -0.21146746f,
        0.0077584267f, -0.026574978f, 0.09955348f, -0.001971074f, 0.0043993692f, -0.0046611547f,
        0.0057136333f, 0.026024603f, -0.016709479f, 0.099016644f
    }};
    model.delay.fitted = true;
    model.delay.noise_variance = 0.039232884f;
    model.delay.alpha = 225.81413f;
    model.delay.beta = 25.488822f;
    model.delay.weights = {{
        0.25781711f, 0.00023314045f, 0.050267617f, 0.042135868f, 0.14690063f, 0.013084332f,
        0.0013004893f
    }};
    model.delay.cholesky_lower_packed = {{
        0.0058923142f, 2.001501e-20f, 0.0061690659f, -5.076573e-18f, 0.002046908f, 0.013407252f,
        9.252997e-19f, 7.596434e-05f, -1.5645996e-05f, 0.0058748417f, 1.368206e-18f, 9.94342e-05f,
        -2.4594182e-05f, -0.00017130537f, 0.0062979693f, 4.7624667e-18f, -0.00023325747f, -0.011963896f,
        0.00016061058f, -0.0019595045f, 0.005908435f, -1.2530661e-18f, 0.00017920891f, -0.00060179473f,
        0.00011530979f, 0.0014192105f, -0.00067847202f, 0.0058693509f
    }};
    return model;
}();
} // namespace relay_fit
