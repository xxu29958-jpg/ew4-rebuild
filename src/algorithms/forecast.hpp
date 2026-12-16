#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ew4::algorithms {

// A local forecast belongs to one already priced transition at a common
// date and information set. The caller must include all changed inputs
// (actor, quantity, timing, etc.) in Effect. Route names are not effects.
// No binding is different from proof that repeating the effect is free.
enum class Revision { unbound, unchanged, changed };

template<class Key, class Effect>
constexpr Revision revision(const Key& priced, const Key& reached, const Effect& current, const Effect& proposed) {
    if (!(priced == reached)) return Revision::unbound;
    return current == proposed ? Revision::unchanged : Revision::changed;
}

// The population and feature definitions live with the adapter.
inline float normalized_ratio(double amount, double scale, double low = 0., double high = 1.) noexcept {
    return static_cast<float>(std::clamp(amount / scale, low, high));
}

// Nonnegative, finite measurements in a common unit. Smoothing and the
// reference scale are positive adapter parameters, not fitted on the holdout.
struct LogContrast {
    double first, second, smoothing;
    double log_ratio() const noexcept {
        return std::log((first + smoothing) / (second + smoothing));
    }
    double log_scale(double unit) const noexcept {
        return std::log((first + second + 2.0 * smoothing) / unit);
    }
};

// Divide by the entropy of the full alphabet, including channels with zero
// observations. The adapter specifies the no-observations value and cutoffs.
// Precondition: nonnegative masses with finite sum and nonnegative cutoffs.
template<std::size_t N>
inline float normalized_entropy(const std::array<double, N>& mass, float empty,
                                double mass_floor = 0., double share_floor = 0.) noexcept {
    static_assert(N > 1);
    double total = 0.;
    for (double value : mass) total += value;
    if (total <= mass_floor) return empty;
    double h = 0.;
    for (double value : mass) {
        const double p = value / total;
        if (p > share_floor) h -= p * std::log(p);
    }
    const double inverse = N == 3 ? 0.9102392266268373 : 1. / std::log(static_cast<double>(N));
    return static_cast<float>(std::clamp(h * inverse, 0., 1.));
}

inline float combined_uncertainty(float first, float second, float x, float y, double continuous_weight) noexcept {
    const double probability = 0.5 * (static_cast<double>(first) + second);
    const double continuous = 0.5 * (static_cast<double>(x) + y);
    return static_cast<float>(std::clamp(probability + continuous_weight * continuous, 0.0, 1.0));
}

struct RetentionPolicy {
    float safe_limit;
    float baseline;
    float observed_weight;
    float minimum;
    float maximum;
    float unattended_cap;
    float exposure_floor;
    float exposure_base;
    float exposure_weight;
    float support_gain;
    float decision;
};

struct Retention {
    float probability;
    bool retained;
};

// Apply asymmetric confidence bounds to a binary prediction. No observed
// exposure, pressure without coverage, competing obligations and extra support
// are distinct conditions. Each invocation uses a single coherent observation.
inline Retention retention(const RetentionPolicy& p, float raw, bool applicable, bool exposed,
                           bool competition, bool covered, bool divided, bool supported, float ratio) noexcept {
    if (!applicable) return {0.f, false};
    if (!exposed && !competition) return {p.safe_limit, true};
    if (!exposed) return {std::clamp(p.baseline + p.observed_weight * raw, p.baseline, p.safe_limit), true};
    float value = std::clamp(raw, p.minimum, p.maximum);
    if (!covered) value = std::min(value, p.unattended_cap);
    else if (divided && ratio < 1.0f) {
        value = std::clamp(value * (p.exposure_base + p.exposure_weight * ratio),
                           p.exposure_floor, std::max(p.exposure_floor, value));
    } else if (supported) {
        value = std::clamp(value + p.support_gain * (1.0f - value), p.minimum, p.safe_limit);
    }
    return {value, value >= p.decision};
}

struct ProgressPolicy {
    float constrained;
    float repeated;
    float maximum;
    float threshold;
    int grace;
    float discount;
    float intercept;
    float slope;
    float restricted_value;
};

struct ProgressForecast {
    float probability;
    bool achieved;
    float momentum;
};

inline ProgressForecast forecast_progress(const ProgressPolicy& p, float raw, int horizon, int stake,
                                          bool constrained, bool repeated, float competition,
                                          float capacity_ratio) noexcept {
    float chance = raw;
    if (constrained) chance *= p.constrained;
    if (repeated) chance *= p.repeated;
    if (competition < 1.0f) chance *= competition;
    chance = std::clamp(chance, 0.0f, p.maximum);
    const float time = horizon <= p.grace ? 1.0f : 1.0f / (1.0f + p.discount * static_cast<float>(horizon - p.grace));
    const float value = (p.intercept + p.slope * static_cast<float>(stake)) * chance * time *
                        capacity_ratio * competition * (constrained ? p.restricted_value : 1.0f);
    return {chance, chance >= p.threshold, value};
}

inline int remaining_after_loss(int amount, float fraction, float upper, float multiplier) noexcept {
    const float loss = std::clamp(fraction, 0.0f, upper) * multiplier;
    return std::max(0, static_cast<int>(std::lround(static_cast<double>(amount) * (1.0 - loss))));
}

// Piecewise two-party baseline. Reported loss and retained capacity are
// distinct calibration targets. Preserve their independently supplied values.
struct ContestBand {
    int numerator, denominator;
    float on_time, late;
    float primary_loss, other_loss;
    int primary_kept, other_kept;
};

struct ContestProjection {
    float probability;
    float primary_loss;
    float other_loss;
    std::int64_t primary_after;
    std::int64_t other_after;
};

template<std::size_t N>
ContestProjection project_contest(const std::array<ContestBand, N>& bands, const ContestBand& idle,
                                  const ContestBand& ready, int minimum, std::int64_t effective,
                                  std::int64_t resistance, int primary, int other, bool on_time) noexcept {
    static_assert(N > 0);
    const ContestBand* band = effective >= minimum ? &ready : &idle;
    if (resistance != 0) {
        band = &bands.back();
        const auto demand = std::max<std::int64_t>(1, resistance);
        for (const auto& candidate : bands) {
            if (effective * candidate.denominator >= demand * candidate.numerator) {
                band = &candidate;
                break;
            }
        }
    }
    return {on_time ? band->on_time : band->late, band->primary_loss, band->other_loss,
            std::int64_t{primary} * band->primary_kept / 100, std::int64_t{other} * band->other_kept / 100};
}

inline float threshold_probability(bool exposed, std::int64_t primary, std::int64_t other,
                                   int numerator, int denominator, float high, float low) noexcept {
    return !exposed || primary * denominator >= other * numerator ? high : low;
}

// Keep the nonlinear term and the clipped linear term as separate additions.
// Crediting a rival's losses is bounded by the capacity actually committed.
struct RelativeValue {
    double smoothing, amplitude, slope, difference_scale, difference_cap;
    double unopposed_cap, unopposed_scale;
    double credit_cap, credit_share, exchange_scale, exchange_cap;

    template<class Sum>
    void accumulate(Sum& total, int primary, double support, int rival, int initial, int initial_rival) const {
        if (rival > 0) {
            const double available = static_cast<double>(primary) + support;
            const double ratio = LogContrast{available, static_cast<double>(rival), smoothing}.log_ratio();
            const double contrast = std::tanh(ratio * slope);
            if constexpr (requires { total.add_product(amplitude, contrast); }) {
                total.add_product(amplitude, contrast);
            } else {
                total += amplitude * contrast;
            }
            total += std::clamp((available - rival) / difference_scale, -difference_cap, difference_cap);
        } else {
            total += std::min(unopposed_cap, static_cast<double>(primary) / unopposed_scale);
        }
        const double change = static_cast<double>(primary) - initial;
        const double other_loss = std::max(0.0, static_cast<double>(initial_rival) - rival);
        const double credit = std::min(other_loss, static_cast<double>(std::max(0, initial)) * credit_cap);
        total += std::clamp((change + credit_share * credit) / exchange_scale, -exchange_cap, exchange_cap);
    }
};

inline double binary_value(double probability, double gain, double loss) noexcept {
    return probability * gain - (1.0 - probability) * loss;
}

} // namespace ew4::algorithms
