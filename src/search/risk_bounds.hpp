#pragma once

#include "risk.hpp"

#include <bit>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace ew4::search {

// Offline reconstruction on a fixed panel. Unknown observations need hard
// inclusive bounds. An infeasible record provides no elimination evidence.
struct ObservationRange {
    int low;
    int high;
};

struct RiskConstraints {
    std::int64_t total_low = std::numeric_limits<std::int64_t>::lowest();
    std::int64_t total_high = std::numeric_limits<std::int64_t>::max();
    std::optional<std::int64_t> truncated_mean;
};

struct RiskPoint {
    int mean;
    int tail;
};

// A fixed, equally weighted comparison with one unknown integer observation.
// Read-only sensitivity analysis. Never convert probes into samples or visits.
class MissingReturn {
public:
    explicit MissingReturn(std::span<const int> known) {
        static_assert(std::numeric_limits<int>::digits <= 31);
        if (known.size() >= static_cast<std::size_t>(std::numeric_limits<int>::max()))
            throw std::invalid_argument("invalid risk support size");
        count_ = static_cast<Wide>(known.size()) + 1;
        if (known.empty()) return;
        std::vector<int> values(known.begin(), known.end());
        for (int v : values) sum_ += v;
        const auto pivot = values.begin() + static_cast<int>(count_ / 4);
        std::nth_element(values.begin(), pivot, values.end());
        right_ = *pivot;
        for (auto it = values.begin(); it != pivot; ++it) {
            left_ = std::max(left_, *it);
            full_ += Wide{4} * *it;
        }
    }

    RiskPoint components(int y) const noexcept {
        // Inserting below the full prefix displaces its largest item into
        // the fractional slot. Above that slot only the overall sum changes.
        const auto full = full_ + 4 * std::min<Wide>(0, Wide{y} - left_);
        const auto tail = full + (count_ % 4) * std::clamp(y, left_, right_);
        return {static_cast<int>((sum_ + y) / count_), static_cast<int>(tail / count_)};
    }

    // The caller proves that ahead(mean, tail) is pure and nondecreasing.
    // The opponent and tie order must be fixed. A boundary inside this box
    // says nothing about which returns the rules can actually realize.
    template<class Monotone>
    std::optional<int> first(ObservationRange box, Monotone ahead) const {
        if (box.low > box.high) throw std::invalid_argument("empty return interval");
        Wide lo = box.low, hi = Wide{box.high} + 1;
        while (lo < hi) {
            const auto mid = lo + (hi - lo) / 2;
            if (ahead(components(static_cast<int>(mid)))) hi = mid;
            else lo = mid + 1;
        }
        if (lo > box.high) return std::nullopt;
        return static_cast<int>(lo);
    }

private:
    using Wide = std::int64_t;
    Wide count_ = 0, sum_ = 0, full_ = 0;
    int left_ = std::numeric_limits<int>::lowest();
    int right_ = std::numeric_limits<int>::max();
};

struct RiskBounds {
    RiskPoint lower;
    RiskPoint upper;
    bool lower_certified_exact;
};

namespace risk_bounds_detail {
using Wide = std::int64_t;
using Ranges = std::span<const ObservationRange>;

inline int tail(std::vector<int>& values) {
    std::sort(values.begin(), values.end());
    auto it = values.begin();
    return lower_tail_quarter(static_cast<int>(values.size()), [&] { return *it++; });
}

// At fixed total, integer water filling maximizes each sorted lower prefix.
// The last few units can go to any active coordinate at the common level.
inline int upper_tail(Ranges bounds, Wide total, Wide ceiling) {
    Wide lo = bounds.front().low, hi = bounds.front().high;
    for (const auto& b : bounds) {
        lo = std::min<Wide>(lo, b.low);
        hi = std::max<Wide>(hi, b.high);
    }
    if (total == ceiling) lo = hi;
    while (lo < hi) {
        const Wide mid = lo + (hi - lo + 1) / 2;
        Wide sum = 0;
        for (const auto& b : bounds) sum += std::clamp<Wide>(mid, b.low, b.high);
        if (sum <= total) lo = mid;
        else hi = mid - 1;
    }
    std::vector<int> values;
    values.reserve(bounds.size());
    for (const auto& b : bounds) {
        const int v = std::clamp(static_cast<int>(lo), b.low, b.high);
        values.push_back(v);
        total -= v;
    }
    for (std::size_t i = 0; total && i < values.size(); ++i) {
        if (values[i] == lo && lo < bounds[i].high) {
            ++values[i];
            --total;
        }
    }
    return tail(values);
}

// The lower tail is the minimum over placements of the full and residual
// weights. Start at all upper endpoints and spend the required reduction
// on the weight-four positions first. For a long panel with few unknowns,
// sort the fixed observations once. They optimally fill the remaining slots
// in order. At most 42 placements for n <= 8, or 48 for four unknowns.
inline int exact_lower_tail(Ranges bounds, Wide reduction, std::span<const int> fixed = {}) {
    const auto m = static_cast<int>(bounds.size());
    if (m > 8) throw std::invalid_argument("too many unknown risk values to enumerate");
    const int n = m + static_cast<int>(fixed.size());
    const int k = n / 4, r = n % 4;
    Wide best = std::numeric_limits<Wide>::max();
    for (unsigned mask = 0; mask < (1u << m); ++mask) {
        const int rest_full = k - std::popcount(mask);
        if (rest_full < 0 || rest_full > static_cast<int>(fixed.size())) continue;
        const auto rest_count = static_cast<std::size_t>(rest_full);
        Wide low = 0, high = 0;
        for (int v : fixed.first(rest_count)) low += v;
        high = low;
        for (int i = 0; i < m; ++i) {
            if (!(mask & (1u << i))) continue;
            const auto& b = bounds[static_cast<std::size_t>(i)];
            low += b.low;
            high += b.high;
        }
        const Wide base = 4 * std::max(low, high - reduction);
        if (!r) {
            best = std::min(best, base);
            continue;
        }
        if (rest_count < fixed.size()) {
            best = std::min(best, base + static_cast<Wide>(r) * fixed[rest_count]);
        }
        const Wide rest = std::max<Wide>(0, reduction - (high - low));
        for (int i = 0; i < m; ++i) {
            if (mask & (1u << i)) continue;
            const auto& b = bounds[static_cast<std::size_t>(i)];
            best = std::min(best, base + r * std::max<Wide>(b.low, b.high - rest));
        }
    }
    return static_cast<int>(best / n);
}

// Five integer multipliers give valid lower bounds even with a duality gap.
// Price 0 recovers the low corner. Price 4 charges 4 per unit of reduction.
// A boundary item chosen from the cheapest k must vacate its full-weight slot.
inline int relaxed_lower_tail(Ranges bounds, Wide reduction) {
    const auto k = bounds.size() / 4;
    const Wide n = static_cast<Wide>(bounds.size()), r = n % 4;
    std::vector<std::pair<Wide, Wide>> costs;
    costs.reserve(bounds.size());
    Wide best = std::numeric_limits<Wide>::lowest();
    for (Wide price = 0; price <= 4; ++price) {
        costs.clear();
        const Wide edge = std::min(price, r);
        for (const auto& b : bounds) {
            costs.emplace_back((4 - price) * b.low + price * b.high,
                               (r - edge) * b.low + edge * b.high);
        }
        std::sort(costs.begin(), costs.end());
        Wide value = -price * reduction;
        for (std::size_t i = 0; i < k; ++i) value += costs[i].first;
        if (r) {
            Wide extra = std::numeric_limits<Wide>::max();
            for (std::size_t i = 0; i < costs.size(); ++i) {
                const Wide replacement = i < k ? costs[k].first - costs[i].first : 0;
                extra = std::min(extra, replacement + costs[i].second);
            }
            value += extra;
        }
        best = std::max(best, value);
    }
    return static_cast<int>(best / n);
}
} // namespace risk_bounds_detail

// The endpoints bound (mean, lower quarter) jointly. They also bound any
// coordinatewise nondecreasing adjustment held fixed throughout the panel.
// Retain ties. Neither this routine nor its work participates in scheduling.
inline std::optional<RiskBounds> bound_risk(std::span<const ObservationRange> bounds,
                                           RiskConstraints hint = {}) {
    using namespace risk_bounds_detail;
    static_assert(std::numeric_limits<int>::digits <= 31);
    // Leave ample room for 4 * sum(high - low) and all intermediate costs.
    if (bounds.empty() || bounds.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / 16))
        throw std::invalid_argument("invalid risk support size");
    const Wide n = static_cast<Wide>(bounds.size());
    Wide floor = 0, ceiling = 0;
    std::size_t missing = 0;
    for (const auto& b : bounds) {
        if (b.low > b.high) return std::nullopt;
        if (b.low != b.high) ++missing;
        floor += b.low;
        ceiling += b.high;
    }
    Wide a = std::max(floor, hint.total_low), b = std::min(ceiling, hint.total_high);
    if (a > b) return std::nullopt;
    if (hint.truncated_mean) {
        const auto m = *hint.truncated_mean;
        if (m < a / n || m > b / n) return std::nullopt;
        a = std::max(a, n * m - (m <= 0 ? n - 1 : 0));
        b = std::min(b, n * m + (m >= 0 ? n - 1 : 0));
        if (a > b) return std::nullopt;
    }
    const int upper = upper_tail(bounds, b, ceiling);
    int lower = upper;
    const bool exact = a == floor || a == ceiling || n <= 8 || missing <= 4;
    if (a == floor) {
        std::vector<int> values;
        values.reserve(bounds.size());
        for (const auto& range : bounds) values.push_back(range.low);
        lower = tail(values);
    } else if (a != ceiling && n > 8 && missing <= 4) {
        std::vector<int> fixed;
        std::vector<ObservationRange> unknown;
        for (const auto& range : bounds) {
            if (range.low == range.high) fixed.push_back(range.low);
            else unknown.push_back(range);
        }
        std::sort(fixed.begin(), fixed.end());
        lower = exact_lower_tail(unknown, ceiling - a, fixed);
    } else if (a != ceiling) {
        lower = n <= 8 ? exact_lower_tail(bounds, ceiling - a) : relaxed_lower_tail(bounds, ceiling - a);
    }
    return RiskBounds{{static_cast<int>(a / n), lower}, {static_cast<int>(b / n), upper},
                      exact || lower == upper};
}

} // namespace ew4::search
