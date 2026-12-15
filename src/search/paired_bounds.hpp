#pragma once

#include "risk_bounds.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ew4::search {

// Offline only. Caller certifies a fixed order of distinct common, equally
// weighted scenarios. The full completions form a product of these rows.
// If the domain imposes extra constraints, use only the outer bound.
struct PairedColumn {
    ObservationRange a, b;
    std::int64_t delta_low, delta_high; // a-b, before reversing for the lower bound
};

struct PairedPoint {
    int a, b;
};

struct PairedUpper {
    // Oriented difference (reverse=true measures B-A), before any additive
    // adjustment. Divide each numerator by the scenario count, then blend.
    std::int64_t mean_numerator, tail_numerator;
    std::int64_t attained, outer; // integer score maximum in [attained, outer]
    // Witnesses are always in the input order, even with reverse=true.
    std::vector<PairedPoint> relaxed, witness;
    std::vector<std::pair<int, int>> thresholds;
    bool exact() const noexcept { return attained == outer; }
};

namespace paired_detail {
using Wide = std::int64_t;
using Columns = std::span<const PairedColumn>;
using Proof = std::span<const std::pair<int, int>>;

struct Face {
    int lo, hi; // oriented A range
    Wide delta;
};

inline std::optional<Face> face(PairedColumn r, bool reverse) {
    const Wide l = std::max(r.delta_low, Wide(r.a.low) - r.b.high);
    const Wide h = std::min(r.delta_high, Wide(r.a.high) - r.b.low);
    if (r.a.low > r.a.high || r.b.low > r.b.high || l > h) return std::nullopt;
    // Intersect first. In particular never negate INT64_MIN.
    if (reverse) std::swap(r.a, r.b);
    const Wide d = reverse ? -l : h;
    return Face{static_cast<int>(std::max<Wide>(r.a.low, r.b.low + d)),
                static_cast<int>(std::min<Wide>(r.a.high, r.b.high + d)), d};
}

inline Wide quantize(Wide x, Wide scale, bool nearest) {
    if (!nearest) return x / scale;
    return (x + (x < 0 ? -(scale / 2) : scale / 2)) / scale;
}

// Maximize Q(a)-Q(b) subject to the two intervals and a-b <= diff.
// Within each sign region the gain is periodic. A maximum occurs at the
// last position or immediately before the last step of the denominator.
inline std::pair<Wide, Wide> gain(Wide al, Wide ah, Wide bl, Wide bh,
                                  Wide diff, Wide scale, bool nearest = false) {
    const Wide first = std::max(bl, al - diff), last = std::min(bh, ah - diff);
    auto at = [&](Wide b) {
        return std::pair{quantize(std::min(ah, b + diff), scale, nearest) - quantize(b, scale, nearest), b};
    };
    auto best = at(first);
    if (first >= last) return best;
    std::array<Wide, 4> cuts{first, last + 1, std::clamp<Wide>(0, first, last + 1),
                            std::clamp(-diff, first, last + 1)};
    std::sort(cuts.begin(), cuts.end());
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        const Wide right = cuts[i] - 1;
        if (right < cuts[i-1]) continue;
        best = std::max(best, at(right));
        const Wide c = nearest ? (scale - (right < 0)) / 2 : (right < 0 ? scale - 1 : 0);
        const Wide step = right - ((right + c) % scale + scale) % scale;
        if (step > cuts[i-1]) best = std::max(best, at(step - 1));
    }
    return best;
}

struct Totals {
    Wide sum, tail;
    int pivot;
};

inline Totals totals(std::vector<int>& v) {
    // Select a lower quartile, including fractional mass at this value.
    const auto k = (v.size() - 1) / 4;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    const int pivot = v[k];
    Wide tail = static_cast<Wide>(v.size()) * pivot, sum = 0;
    for (const int z : v) {
        sum += z;
        if (z < pivot) tail -= 4 * (Wide(pivot) - z);
    }
    return {sum, tail, pivot};
}

struct Blend {
    Wide n, p, q;
    Wide mix(Totals t) const { return (q - p) * (t.sum / n) + p * (t.tail / n); }
    Wide score(Totals t) const { return quantize(mix(t), q, true); }

    std::pair<Wide, Wide> cover(Totals al, Totals ah, Totals bl, Totals bh, Wide tail) const {
        const Wide g = std::gcd(n, Wide(4));
        auto [m, target] = gain(al.sum, ah.sum, bl.sum, bh.sum, ah.sum - bh.sum, n);
        const auto t = gain(al.tail/g, ah.tail/g, bl.tail/g, bh.tail/g, tail/g, n/g);
        const auto bound = gain(mix(al), mix(ah), mix(bl), mix(bh),
                                (q - p) * m + p * t.first, q, true);
        return {bound.first, target};
    }
};
} // namespace paired_detail

// Maximum of a common rational mean / lower-quarter blend. No floating
// point, saturation or candidate ordering. Reject malformed input. With
// 32-bit observations, at most 10^6 rows and denominator <=10^6 all sums,
// signed differences and the quantizer calculations fit signed 64 bits.
// This is an arithmetic envelope, independent of any search budget.
inline std::optional<PairedUpper> bound_paired_difference(
        paired_detail::Columns columns, int numerator, int denominator, bool reverse = false) {
    using namespace paired_detail;
    static_assert(std::numeric_limits<int>::digits <= 31);
    if (columns.empty() || columns.size() > 1'000'000 || numerator < 0 || denominator <= 0 ||
        denominator > 1'000'000 || numerator > denominator) return std::nullopt;
    const auto unit = std::gcd(numerator, denominator);
    const Blend mix{static_cast<Wide>(columns.size()), numerator / unit, denominator / unit};
    std::vector<Face> rows;
    std::vector<int> levels;
    PairedUpper out{};
    for (auto r : columns) {
        const auto f = face(r, reverse);
        if (!f) return std::nullopt;
        rows.push_back(*f);
        levels.push_back(f->lo);
        levels.push_back(f->hi);
        out.mean_numerator += f->delta;
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    std::vector<PairedPoint> point(columns.size());
    std::vector<int> a(columns.size()), b(columns.size());
    auto set = [&](std::size_t i, int x) {
        const auto y = static_cast<int>(x - rows[i].delta);
        point[i] = reverse ? PairedPoint{y, x} : PairedPoint{x, y};
        a[i] = x;
        b[i] = y;
    };
    auto evaluate = [&]() {
        const auto u = totals(a), v = totals(b);
        const Wide score = mix.score(u) - mix.score(v);
        if (out.witness.empty() || score > out.attained) {
            out.witness = point;
            out.attained = score;
        }
        return std::pair{u, v};
    };
    Totals al{}, ah{}, bl{}, bh{};
    for (const int t : levels) {
        for (std::size_t i = 0; i < rows.size(); ++i) set(i, std::clamp(t, rows[i].lo, rows[i].hi));
        const auto [u, v] = evaluate();
        if (t == levels.front()) { al = u; bl = v; }
        if (t == levels.back()) { ah = u; bh = v; }
        out.thresholds.emplace_back(t, v.pivot);
        if (out.relaxed.empty() || u.tail - v.tail > out.tail_numerator) {
            out.relaxed = point;
            out.tail_numerator = u.tail - v.tail;
        }
    }
    auto [cap, target] = mix.cover(al, ah, bl, bh, out.tail_numerator);
    out.outer = cap;
    if (cap > out.attained) {
        // The desired sum is reachable on the grid. This always closes a
        // pure-mean comparison, including truncation across zero.
        Wide left = target - bl.sum;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const Wide inc = std::min(left, Wide(rows[i].hi) - rows[i].lo);
            set(i, static_cast<int>(rows[i].lo + inc));
            left -= inc;
        }
        evaluate();
    }
    return out;
}

// Validate only the raw continuous extremum, without trusting the solver,
// its ordering of equal values, its integer results, or its choice of pivots.
// For every A threshold t, any tau yields a lower bound for the B tail.
inline bool check_paired_relaxation(paired_detail::Columns columns, bool reverse,
                                     std::span<const PairedPoint> witness,
                                     paired_detail::Proof proof,
                                     std::int64_t mean_numerator, std::int64_t tail_numerator) {
    using namespace paired_detail;
    if (columns.empty() || columns.size() > 1'000'000 || columns.size() != witness.size()) return false;
    std::vector<int> a, b, levels;
    std::vector<Face> rows;
    Wide mean = 0;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        const auto f = face(columns[i], reverse);
        if (!f) return false;
        rows.push_back(*f);
        levels.push_back(f->lo);
        levels.push_back(f->hi);
        auto [x, y] = witness[i];
        if (reverse) std::swap(x, y);
        if (x < f->lo || x > f->hi || Wide(x) - y != f->delta) return false;
        a.push_back(x);
        b.push_back(y);
        mean += f->delta;
    }
    auto tail = [](std::vector<int>& v) {
        std::sort(v.begin(), v.end());
        Wide sum = 0;
        for (std::size_t k = 0; k < v.size(); ++k) sum += v[k/4];
        return sum;
    };
    if (mean != mean_numerator || tail(a) - tail(b) != tail_numerator) return false;
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    if (levels.size() != proof.size()) return false;
    for (std::size_t j = 0; j < levels.size(); ++j) {
        const auto [t, tau] = proof[j];
        if (t != levels[j]) return false;
        Wide cap = static_cast<Wide>(columns.size()) * (Wide(t) - tau);
        for (const auto& r : rows) {
            const Wide z = std::clamp(t, r.lo, r.hi) - r.delta;
            cap -= 4 * std::max<Wide>(0, Wide(t) - r.hi);
            cap += 4 * std::max<Wide>(0, tau - z);
        }
        if (cap > tail_numerator) return false;
    }
    return true;
}

} // namespace ew4::search
