#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace ew4::search {

// Empirical lower-tail mean at alpha=.25, with fractional boundary mass.
// A callback lets both a sorted linked sample set and a vector use this rule.
template<class Next>
int lower_tail_quarter(int count, Next&& next) {
    if (count <= 0) return 0;
    std::int64_t sum = 0;
    for (int weight = count; weight > 0; weight -= 4)
        sum += static_cast<std::int64_t>(std::min(4, weight)) * next();
    return static_cast<int>(sum / count);
}

struct RiskScore {
    int expected_val = 0;
    int worst_val = 0;
    int total_score = 0;
};

struct TailPreference {
    double base;
    double sensitivity;
    double minimum;
    double maximum;
    double weight(int aggregate, int observations) const noexcept {
        return std::clamp(base - sensitivity * aggregate / std::max(1, observations), minimum, maximum);
    }
};

struct RiskAdjustment {
    double tail_weight;
    int transition_cost;
    int information;
    int information_cap;

    // For a convex tail weight the rounded blend fits in int, but the two
    // adjustments may cross either end even when they cancel each other.
    std::int64_t wide_score(int expected, int worst) const noexcept {
        const auto value = std::lerp(static_cast<double>(expected), static_cast<double>(worst), tail_weight);
        return static_cast<std::int64_t>(std::lround(value)) - transition_cost + std::min(information_cap, information);
    }

    int operator()(int expected, int worst) const noexcept {
        const auto score = wide_score(expected, worst);
        return static_cast<int>(std::clamp<std::int64_t>(score, std::numeric_limits<int>::lowest(),
                                                         std::numeric_limits<int>::max()));
    }
};

inline RiskScore summarize_risk(std::vector<int> values, RiskAdjustment adjustment) {
    if (values.empty()) return {};
    std::int64_t sum = 0;
    for (int value : values) sum += value;
    const int mean = static_cast<int>(sum / static_cast<std::int64_t>(values.size()));
    std::sort(values.begin(), values.end());
    auto it = values.begin();
    const int tail = lower_tail_quarter(static_cast<int>(values.size()), [&]() { return *it++; });
    return {mean, tail, adjustment(mean, tail)};
}

} // namespace ew4::search
