#pragma once
#include "bayesian.hpp"
#include <string_view>

namespace relay_fit {
inline constexpr std::string_view schema = "relay.1.departure";
inline constexpr std::string_view training_sha256 = "cdaf57de3f86d8c2db74e86d9ed4b13d5828bc50098ae8aabf91ac29833840e4";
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
        1.1286089f, 3.8057743f, 1.5616798f, 314.07612f, 3.2467192f, 275.7979f
    }};
    model.stds = {{
        1.0483059f, 2.8724537f, 0.69833045f, 429.1137f, 1.7059479f, 325.35753f
    }};
    model.deadline.fitted = true;
    model.deadline.temperature = 0.74480784f;
    model.deadline.l2_lambda = 0.1f;
    model.deadline.weights = {{
        2.8445685f, 3.1949007f, -0.62327423f, -0.23210514f, -1.7438042f, -0.065624032f,
        -0.3800359f
    }};
    model.deadline.cholesky_lower_packed = {{
        0.34747258f, 0.33755688f, 0.22529688f, -0.044588286f, 0.028038834f, 0.24435735f,
        -0.01328006f, -0.0091724685f, 0.012330725f, 0.17733973f, -0.12697522f, -0.083975306f,
        0.0079072545f, -0.0039157479f, 0.20227745f, -0.028701402f, -0.028728867f, -0.17952919f,
        0.016166266f, -0.049075392f, 0.19017609f, -0.025161243f, -0.0046499713f, 0.013417131f,
        -0.016749925f, 0.053712986f, 0.00950195f, 0.19168712f
    }};
    model.delay.fitted = true;
    model.delay.noise_variance = 0.037548192f;
    model.delay.alpha = 223.95342f;
    model.delay.beta = 26.632441f;
    model.delay.weights = {{
        0.26334208f, -0.00096130186f, 0.041689533f, 0.042499447f, 0.14786359f, 0.021410759f,
        0.0072646066f
    }};
    model.delay.cholesky_lower_packed = {{
        0.0099273201f, 2.203767e-18f, 0.010059283f, 1.52143e-18f, 0.0023724586f, 0.014816332f,
        -4.5808134e-20f, -0.00053867119f, -0.00040431863f, 0.009836535f, 1.3921865e-18f, 0.00039989327f,
        -0.00081630455f, -0.000408593f, 0.010794541f, -6.6561638e-19f, -0.00075443674f, -0.010795809f,
        0.00057383481f, -0.0035537644f, 0.0098303165f, -2.5462096e-19f, -0.00050437204f, 6.7955628e-05f,
        -0.00013307188f, 0.0025717696f, 0.00046000008f, 0.009819548f
    }};
    return model;
}();
} // namespace relay_fit
