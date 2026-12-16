#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ew4::algorithms {

// Integer ratios are observations, never counters. Empty has no intrinsic
// ratio. Report a domain-specific convention only at the adapter boundary.
constexpr std::optional<int> per_thousand(std::int64_t quantity, std::int64_t capacity) noexcept {
    if (capacity <= 0 || quantity < 0 || quantity > capacity) return {};
    if (quantity <= std::numeric_limits<std::int64_t>::max() / 1000)
        return static_cast<int>(quantity * 1000 / capacity);
    int lo = 0, hi = 1001;
    while (lo + 1 < hi) {
        const int m = (lo + hi) / 2;
        const auto required = (capacity / 1000) * m + ((capacity % 1000) * m + 999) / 1000;
        if (quantity >= required) lo = m;
        else hi = m;
    }
    return lo;
}

struct Member {
    int current = 0;
    int maximum = 0;
    bool flagged = false;

    constexpr bool valid() const noexcept { return current > 0 && current <= maximum; }
    bool operator==(const Member&) const = default;
};

// A roster at one named instant. A future contribution forecast is a
// separate statistic, never a change to the physical state of a member.
struct Roster {
    std::int64_t current = 0;
    std::int64_t maximum = 0;
    int members = 0;
    int flagged = 0;
    bool operator==(const Roster&) const = default;

    constexpr bool valid() const noexcept {
        return members >= 0 && flagged >= 0 && flagged <= members && current >= members &&
               maximum >= current && maximum <= std::int64_t{members} * std::numeric_limits<int>::max();
    }
    constexpr bool include(Member m) noexcept {
        if (!valid() || !m.valid() || members == std::numeric_limits<int>::max()) return false;
        current += m.current;
        maximum += m.maximum;
        ++members;
        flagged += static_cast<int>(m.flagged);
        return true;
    }
    // The owner must establish identity separately. These arithmetic checks
    // alone do not prove membership in the claimed group.
    constexpr bool remove(Member m) noexcept {
        if (!valid() || !m.valid() || !members) return false;
        const Roster rest{current - m.current, maximum - m.maximum, members - 1,
                          flagged - static_cast<int>(m.flagged)};
        if (!rest.valid()) return false;
        *this = rest;
        return true;
    }
};

constexpr bool move_member(Roster& source, Roster& destination, Member m) noexcept {
    Roster rest = source;
    if (!rest.remove(m)) return false;
    if (&source == &destination) return true;
    if (!destination.include(m)) return false;
    source = rest;
    return true;
}

struct LossRange {
    std::int64_t lower;
    std::int64_t upper;
    bool operator==(const LossRange&) const = default;
};

// Exact for an unrestricted integer loss across eligible/ineligible stock,
// an outer range if individuals cannot be split. No independence assumption.
constexpr std::optional<LossRange> remaining_subset(std::int64_t total, std::int64_t subset,
                                                     std::int64_t loss) noexcept {
    if (subset < 0 || loss < 0 || subset > total || loss > total) return {};
    return LossRange{std::max<std::int64_t>(0, subset - loss), std::min(subset, total - loss)};
}

// When each member can lose any integer in its own interval, the
// Minkowski sum on each side of the partition has no gaps. Aggregate
// intervals suffice even with caps. A whole-member exit, a second shared
// resource or a correlation can introduce holes and invalidate tightness.
constexpr std::optional<LossRange> remaining_after_bounded_loss(
    std::int64_t total, std::int64_t subset, std::int64_t loss,
    LossRange subset_loss, LossRange other_loss) noexcept {
    if (!remaining_subset(total, subset, loss) ||
        subset_loss.lower < 0 || subset_loss.upper < subset_loss.lower || subset_loss.upper > subset ||
        other_loss.lower < 0 || other_loss.upper < other_loss.lower || other_loss.upper > total - subset)
        return {};
    const auto least = std::max(subset_loss.lower, loss - other_loss.upper);
    const auto most = std::min(subset_loss.upper, loss - other_loss.lower);
    if (least > most) return {};
    return LossRange{subset - most, subset - least};
}

struct Assignment {
    Member member;
    std::size_t group;
    std::size_t type;
    bool eligible;
    int contribution;
    bool operator==(const Assignment&) const = default;
};

struct Reassignment {
    std::size_t id; // stable slot in a trusted inventory
    std::size_t source;
    std::size_t destination;
    int contribution;
};

template<std::size_t N>
struct Cohort {
    Roster roster{};
    std::int64_t credited = 0;
    std::int64_t eligible = 0;
    std::array<std::int64_t, N> by_type{};
    bool operator==(const Cohort&) const = default;

    constexpr bool valid() const noexcept {
        if (!roster.valid() || credited > roster.current || eligible < 0 || eligible > credited) return false;
        auto rest = credited;
        for (auto v : by_type) {
            if (v < 0 || v > rest) return false;
            rest -= v;
        }
        return rest == 0;
    }

    constexpr bool apply(const Assignment& a, bool add) noexcept {
        if (a.type >= N || a.contribution < 0 || a.contribution > a.member.current || !valid()) return false;
        auto next = *this;
        if (!(add ? next.roster.include(a.member) : next.roster.remove(a.member))) return false;
        const int delta = add ? a.contribution : -a.contribution;
        next.credited += delta;
        if (a.eligible) next.eligible += delta;
        next.by_type[a.type] += delta;
        if (!next.valid()) return false;
        *this = next;
        return true;
    }
};

// Offline reference for simultaneous, reassignable groups. Inventory slots
// are unique, and the initial accounts must match the inventory. Capacity,
// permission, travel and expiry constraints are external prerequisites.
// Remove every departure before crediting arrivals. Same-group repricing
// changes effective quantities only. Invalid batches leave no partial edits.
template<std::size_t N>
bool reassign(std::span<Cohort<N>> groups, std::span<Assignment> inventory,
              std::span<const Reassignment> moves) {
    std::vector<Cohort<N>> staged(groups.begin(), groups.end());
    std::vector<unsigned char> seen(inventory.size(), 0);
    for (const auto& m : moves) {
        if (m.id >= inventory.size() || seen[m.id] || m.source >= groups.size() || m.destination >= groups.size())
            return false;
        const auto& a = inventory[m.id];
        if (a.group != m.source || !staged[m.source].apply(a, false)) return false;
        seen[m.id] = 1;
    }
    for (const auto& m : moves) {
        auto a = inventory[m.id];
        a.group = m.destination;
        a.contribution = m.contribution;
        if (!staged[m.destination].apply(a, true)) return false;
    }
    std::copy(staged.begin(), staged.end(), groups.begin());
    for (const auto& m : moves) {
        auto& a = inventory[m.id];
        a.group = m.destination;
        a.contribution = m.contribution;
    }
    return true;
}

} // namespace ew4::algorithms
