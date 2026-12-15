#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ew4::search {

// Optional analysis of already-completed offers. The real-time decision uses
// continuation.hpp. Retain every row here so decreases and departures are
// resolvable too. No result means no support in this table, not infeasibility.
struct SupportedBest {
    std::optional<int> value;
    std::vector<int> winners;
    std::size_t count = 0;

    void consider(int slot, int score) {
        ++count;
        if (!value || score > *value) {
            value = score;
            winners.clear();
        }
        if (score == *value) winners.push_back(slot);
    }
};

struct ValueChange {
    SupportedBest before;
    SupportedBest after;

    std::optional<std::int64_t> delta() const {
        if (!before.value || !after.value) return std::nullopt;
        return static_cast<std::int64_t>(*after.value) - *before.value;
    }

    // Includes a newly supported group without inventing a previous value.
    std::optional<std::int64_t> contribution(const SupportedBest& old_parent) const {
        if (!after.value || !old_parent.value) return std::nullopt;
        if (const auto gain = delta()) {
            const auto cost = static_cast<std::int64_t>(*old_parent.value) - *before.value;
            return *gain - cost;
        }
        return static_cast<std::int64_t>(*after.value) - *old_parent.value;
    }
};

struct ConditionalChange {
    ValueChange parent;
    std::map<int, ValueChange> groups;

    std::optional<std::int64_t> propagated() const {
        std::optional<std::int64_t> result;
        for (const auto& item : groups) {
            auto value = item.second.contribution(parent.before);
            if (value && (!result || *value > *result)) result = value;
        }
        return result;
    }
};

// A second difference of two restrictions with free completion elsewhere.
// It does not measure interaction between two forced yes/no actions.
struct JointRestriction {
    std::int64_t conflict;     // min(v(X), v(Y)) - v(X and Y)
    std::int64_t excluded;     // v(all) - max(v(X), v(Y))

    std::int64_t difference() const { return conflict - excluded; }
};

// Scope equality must bind the joint support, actor's view, objective,
// time horizon and accounting protocol. Attribute codes have to be stable
// across BOTH snapshots. Slot identities and tie order are local to each.
template<std::size_t Dimensions, class Scope>
class CompletionTable {
public:
    using Filter = std::array<std::optional<int>, Dimensions>;
    struct Row {
        int slot;
        std::array<int, Dimensions> attributes;
        int value;
    };

    explicit CompletionTable(Scope scope, std::vector<Row> rows)
        : scope_(std::move(scope)), rows_(std::move(rows)) {
        // Designed for a small final set. Avoid an extra map on construction.
        for (auto it = rows_.begin(); it != rows_.end(); ++it) {
            if (it->slot < 0 || std::any_of(rows_.begin(), it, [&](const auto& r) { return r.slot == it->slot; }))
                throw std::invalid_argument("missing or duplicate complete offer");
        }
    }

    SupportedBest best(const Filter& filter = {}) const {
        SupportedBest result;
        for (const auto& row : rows_) {
            if (matches(row, filter)) result.consider(row.slot, row.value);
        }
        return result;
    }

    // X and Y are additional filters on the same base set. The common
    // optimum can disappear even when both single optima remain supported.
    std::optional<JointRestriction> interaction(const Filter& base, const Filter& x,
                                                 const Filter& y) const {
        std::optional<int> all, first, second, both;
        const auto raise = [](std::optional<int>& best, int value) {
            if (!best || value > *best) best = value;
        };
        for (const auto& row : rows_) {
            if (!matches(row, base)) continue;
            const bool in_x = matches(row, x), in_y = matches(row, y);
            raise(all, row.value);
            if (in_x) raise(first, row.value);
            if (in_y) raise(second, row.value);
            if (in_x && in_y) raise(both, row.value);
        }
        if (!both) return std::nullopt;
        return JointRestriction{static_cast<std::int64_t>(std::min(*first, *second)) - *both,
                                static_cast<std::int64_t>(*all) - std::max(*first, *second)};
    }

    // Split any intersection of conditions on one still-free attribute.
    // The adapter supplies an explicit category for every choice (including
    // declining one). Missing observations must never be fabricated as rows.
    ConditionalChange compare(const CompletionTable& next, const Filter& filter, std::size_t axis) const {
        if (axis >= Dimensions || filter[axis] || !(scope_ == next.scope_))
            throw std::invalid_argument("incompatible conditional comparison");
        ConditionalChange result;
        const auto collect = [&](const auto& rows, SupportedBest ValueChange::*side) {
            for (const auto& row : rows) {
                if (!matches(row, filter)) continue;
                (result.parent.*side).consider(row.slot, row.value);
                (result.groups[row.attributes[axis]].*side).consider(row.slot, row.value);
            }
        };
        collect(rows_, &ValueChange::before);
        collect(next.rows_, &ValueChange::after);
        return result;
    }

private:
    static bool matches(const Row& row, const Filter& filter) {
        for (std::size_t i = 0; i < Dimensions; ++i) {
            if (filter[i] && *filter[i] != row.attributes[i]) return false;
        }
        return true;
    }
    Scope scope_;
    std::vector<Row> rows_;
};

// Sharp bounds on the cost of restricting a group to the retained subset,
// given only simultaneous independent box bounds. Safe for dependent rows
// too. The complement prevents comparing a retained row against itself.
struct ScoreInterval {
    int low, high;
};

struct CostInterval {
    std::int64_t low, high;
};

inline CostInterval restriction_bounds(ScoreInterval retained, std::optional<ScoreInterval> excluded) {
    if (retained.low > retained.high || (excluded && excluded->low > excluded->high))
        throw std::invalid_argument("inverted maximum bounds");
    if (!excluded) return {0, 0};
    return {std::max<std::int64_t>(0, static_cast<std::int64_t>(excluded->low) - retained.high),
            std::max<std::int64_t>(0, static_cast<std::int64_t>(excluded->high) - retained.low)};
}

// Entries in row-major order bound score(excluded i) - score(retained j).
// The caller must supply simultaneous bounds for the whole Cartesian product
// in the same scope. Exact shared offsets can cancel in each pair.
inline CostInterval paired_restriction_bounds(std::size_t retained, std::size_t excluded,
                                               std::span<const CostInterval> differences) {
    if (!retained || differences.size() % retained || differences.size() / retained != excluded)
        throw std::invalid_argument("incomplete pair bounds");
    CostInterval result{0, 0};
    for (std::size_t i = 0; i < excluded; ++i) {
        const auto row = differences.subspan(i * retained, retained);
        CostInterval minimum = row.front();
        for (const auto& pair : row) {
            if (pair.low > pair.high) throw std::invalid_argument("inverted difference bounds");
            minimum.low = std::min(minimum.low, pair.low);
            minimum.high = std::min(minimum.high, pair.high);
        }
        result.low = std::max(result.low, minimum.low);
        result.high = std::max(result.high, minimum.high);
    }
    return result;
}

} // namespace ew4::search
