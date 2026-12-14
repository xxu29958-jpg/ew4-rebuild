#pragma once
#include "probability.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>

namespace ew4::algorithms::mixture {

struct Component {
    double weight;
    double prior;
};

struct Totals {
    double weight = 0, prior = 0;
    std::size_t rows = 0;
};

// Views refer to caller-owned, disjoint work buffers. Read outputs only
// after success. The entire row, including inactive columns, is overwritten.
template<std::size_t Capacity>
struct Row {
    std::array<double, Capacity>& share;
    std::array<double, Capacity>& unobserved;
    double& marginal;
    double coverage;
};

// Keep the terms in observation order: rounding the likelihood sum before
// adding it to the prior can change a later integer decision.
class LogMass {
    double value_;
public:
    LogMass() : value_(-std::numeric_limits<double>::infinity()) {}
    explicit LogMass(double mass) : value_(mass > 0 ? std::log(mass) : -std::numeric_limits<double>::infinity()) {}
    double value() const noexcept { return value_; }

    void poisson(double count, double rate, double exposure) {
        if (!(count >= 0 && rate > 0 && exposure >= 0) ||
            !std::isfinite(count) || !std::isfinite(rate) || !std::isfinite(exposure))
            value_ = std::numeric_limits<double>::quiet_NaN();
        else value_ += poisson_log_evidence(count, rate, exposure);
    }
    void categorical(double count, double likelihood) {
        if (!(count >= 0 && likelihood >= 0 && likelihood <= 1) || !std::isfinite(count))
            value_ = std::numeric_limits<double>::quiet_NaN();
        else if (count > 0)
            value_ += likelihood ? categorical_log_evidence(count, likelihood)
                                 : -std::numeric_limits<double>::infinity();
    }
};

// The columns are mutually exclusive explanations of the same observations.
// Each distributes one shared quantity across the rows. Condition *within*
// a column, assimilate the observations, then marginalize across columns.
// The adapter supplies a stable forward range, a projection to Row<N>,
// component weights, an initial mass for each column, and ordered evidence.
// No sampling, dynamic allocation or retained view in this calculation.
template<std::size_t N, class Rows, class Project, class Weights, class Prior, class Observe>
std::optional<std::array<double, N>> infer(std::size_t active, double quantity, Rows& rows,
                                         Project project, Weights weights, Prior prior, Observe observe) {
    static_assert(N > 0);
    if (!active || active > N || !(quantity >= 0) || !std::isfinite(quantity)) return {};
    std::array<Totals, N> sums{};
    for (auto& item : rows) {
        const Row<N> row = project(item);
        if (!(row.coverage >= 0 && row.coverage <= 1)) return {};
        row.share.fill(0);
        row.unobserved.fill(0);
        row.marginal = 0;
        for (std::size_t h = 0; h < active; ++h) {
            const Component c = weights(item, h);
            if (!(c.weight >= 0 && c.prior >= 0)) return {};
            row.share[h] = c.weight;
            sums[h].weight += c.weight;
            sums[h].prior += c.prior;
            ++sums[h].rows;
        }
    }
    std::array<LogMass, N> logs{};
    for (std::size_t h = 0; h < active; ++h) {
        const auto& sum = sums[h];
        if (!sum.rows || !std::isfinite(sum.weight) || !std::isfinite(sum.prior)) return {};
        const double mass = prior(h, sum);
        if (!(mass >= 0) || !std::isfinite(mass)) return {};
        if (mass > 0 && sum.weight == 0) return {}; // No conditional distribution.
        logs[h] = LogMass(mass);
    }
    for (auto& item : rows) {
        const Row<N> row = project(item);
        for (std::size_t h = 0; h < active; ++h) {
            if (sums[h].weight == 0) continue;
            const double share = row.share[h] /= sums[h].weight;
            row.unobserved[h] = quantity * share * (1.0 - row.coverage);
            observe(item, h, share, row.coverage, logs[h]);
        }
    }
    std::array<double, N> posterior{};
    for (std::size_t h = 0; h < active; ++h) {
        posterior[h] = logs[h].value();
        if (std::isnan(posterior[h]) || posterior[h] == std::numeric_limits<double>::infinity()) return {};
    }
    if (!normalize_log_masses(std::span(posterior).first(active))) return {};
    for (auto& item : rows) {
        const Row<N> row = project(item);
        for (std::size_t h = 0; h < active; ++h)
            row.marginal += posterior[h] * row.share[h];
    }
    return posterior;
}

} // namespace ew4::algorithms::mixture
