#pragma once

#include "risk_bounds.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace ew4::search {

// Offline analysis, never a source of new observations. The two endpoints
// coincide when the largest signed score difference has been established.
struct GapBound {
    std::int64_t attained;
    std::int64_t upper;
    RiskPoint witness;

    bool exact() const { return attained == upper; }
};

// A single already identified projection under one common ordered panel.
// Every integer in each interval must be allowed independently. Consumers
// of this projection use the SAME completion, including their rounding.
class SharedReturns {
public:
    // work_limit controls both the number of means examined and the total
    // number of (mean, tail) pairs allowed per comparison. This is offline
    // bookkeeping, separate from the number of paid world transitions.
    explicit SharedReturns(std::span<const ObservationRange> columns, std::size_t work_limit)
        : columns_(columns.begin(), columns.end()) {
        const auto bounds = bound_risk(columns_);
        if (!bounds) throw std::invalid_argument("empty observation interval");
        low_ = bounds->lower;
        high_ = bounds->upper;
        if (low_.mean == high_.mean && low_.tail == high_.tail) {
            complete_ = true;
            return;
        }
        // For these shapes every sub-box used to reconstruct a witness
        // has an exact lower boundary too. A relaxed lower bound need not
        // correspond to any actual set of integer observations.
        if (columns_.size() > 8 && std::count_if(columns_.begin(), columns_.end(),
                [](const auto& b) { return b.low != b.high; }) > 4) return;
        using Wide = std::int64_t;
        const auto width = static_cast<Wide>(high_.mean) - low_.mean + 1;
        if (static_cast<std::uint64_t>(width) > work_limit) return;
        for (Wide a = low_.mean; a <= high_.mean; ++a) {
            const auto arc = bound_risk(columns_, {min_total, max_total, a});
            if (!arc || !arc->lower_certified_exact) throw std::logic_error("unverified mean section");
            const auto count = static_cast<std::uint64_t>(static_cast<Wide>(arc->upper.tail) - arc->lower.tail + 1);
            if (count > work_limit) {
                bands_.clear();
                return;
            }
            work_limit -= static_cast<std::size_t>(count);
            bands_.push_back({arc->lower.tail, arc->upper.tail});
        }
        complete_ = true;
    }

    std::size_t size() const { return columns_.size(); }
    bool complete() const { return complete_; }
    RiskPoint low() const { return low_; }
    RiskPoint high() const { return high_; }

    // At fixed truncated mean, the allowed sums form one integer interval.
    // Within it, connect any two vectors by single increments, decrements
    // and unit transfers. Each step moves the lower quarter by at most one
    // after truncation. Hence all integer tails between the extrema occur.
    // Recover an actual vector by asking the same question of sub-boxes.
    std::optional<std::vector<int>> realize(RiskPoint point) const {
        const bool low = point.mean == low_.mean && point.tail == low_.tail;
        const bool high = point.mean == high_.mean && point.tail == high_.tail;
        if (!low && !high && !contains(point)) return std::nullopt;
        auto box = columns_;
        std::vector<int> values;
        values.reserve(size());
        for (auto& cell : box) {
            if (low || high) {
                values.push_back(low ? cell.low : cell.high);
                continue;
            }
            while (cell.low < cell.high) {
                const int end = cell.high;
                const int mid = cell.low + static_cast<int>((std::int64_t{end} - cell.low) / 2);
                cell.high = mid;
                auto section = bound_risk(box, {min_total, max_total, point.mean});
                if (section && section->lower_certified_exact &&
                    section->lower.tail <= point.tail && point.tail <= section->upper.tail) continue;
                cell.low = mid + 1;
                cell.high = end;
            }
            values.push_back(cell.low);
        }
        return values;
    }

    // Both callbacks return signed int scores nondecreasing in each input.
    // They may use different preferences, costs, clipping and tie policies.
    template<class Left, class Right>
    GapBound gap(Left left, Right right) const {
        const auto difference = [&](RiskPoint a, RiskPoint b) {
            const int x = left(a), y = right(b);
            return std::int64_t{x} - y;
        };
        GapBound result{difference(low_, low_), difference(high_, low_), low_};
        const auto visit = [&](RiskPoint p) {
            const auto delta = difference(p, p);
            if (delta > result.attained) {
                result.witness = p;
                result.attained = delta;
            }
        };
        visit(high_);
        if (!complete_) return result;
        std::int64_t a = low_.mean;
        for (auto band : bands_) {
            for (std::int64_t b = band.low; b <= band.high; ++b)
                visit({static_cast<int>(a), static_cast<int>(b)});
            ++a;
        }
        result.upper = result.attained;
        return result;
    }

private:
    static constexpr auto min_total = std::numeric_limits<std::int64_t>::lowest();
    static constexpr auto max_total = std::numeric_limits<std::int64_t>::max();

    bool contains(RiskPoint p) const {
        if (bands_.empty() || p.mean < low_.mean || p.mean > high_.mean) return false;
        const auto b = bands_[static_cast<std::size_t>(std::int64_t{p.mean} - low_.mean)];
        return b.low <= p.tail && p.tail <= b.high;
    }

    std::vector<ObservationRange> columns_;
    RiskPoint low_{}, high_{};
    std::vector<ObservationRange> bands_;
    bool complete_ = false;
};

struct ConditionalGap {
    std::size_t challenger;
    GapBound difference;
};

// max_z [max_{i in left} score_i(z) - max_{k in right} score_k(z)].
// Input sets can overlap. Singletons give pairwise loss, and taking a
// restricted set on the right prices a commitment with free completion.
// The caller binds the rules, time, objective and visible information to
// one scope, and supplies independent groups, not just similar columns.
template<class Score>
std::optional<ConditionalGap> conditional_gap(
    std::span<const SharedReturns> groups, std::span<const std::size_t> group_of,
    std::span<const std::size_t> left, std::span<const std::size_t> right, Score score) {
    if (left.empty() || right.empty()) return std::nullopt;
    const auto projection = [&](std::size_t i) {
        if (i >= group_of.size() || group_of[i] >= groups.size())
            throw std::invalid_argument("missing projection");
        if (groups[group_of[i]].size() != groups.front().size())
            throw std::invalid_argument("different support lengths");
        return group_of[i];
    };
    std::optional<ConditionalGap> result;
    for (auto i : left) {
        const auto g = projection(i);
        const auto& box = groups[g];
        // For this challenger all independent alternatives on the right
        // can simultaneously attain their low corner. Its own group must
        // still be optimized jointly, including any sibling alternatives.
        int floor = std::numeric_limits<int>::lowest();
        bool shares = false;
        for (auto j : right) {
            const auto other = projection(j);
            if (other == g) shares = true;
            else floor = std::max(floor, score(j, groups[other].low()));
        }
        const auto candidate = [&](RiskPoint p) { return score(i, p); };
        const auto opposition = [&](RiskPoint p) {
            int best = floor;
            for (auto j : right) if (group_of[j] == g) best = std::max(best, score(j, p));
            return best;
        };
        const auto peak = std::int64_t{candidate(box.high())} - floor;
        GapBound gap = shares ? box.gap(candidate, opposition) : GapBound{peak, peak, box.high()};
        if (std::find(right.begin(), right.end(), i) != right.end())
            gap.upper = std::min<std::int64_t>(0, gap.upper);
        if (!result) result = ConditionalGap{i, gap};
        else {
            const auto upper = std::max(result->difference.upper, gap.upper);
            if (gap.attained > result->difference.attained) *result = ConditionalGap{i, gap};
            result->difference.upper = upper;
        }
    }
    return result;
}

} // namespace ew4::search
