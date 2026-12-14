#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace ew4::algorithms::cover {

// Each source may contribute nothing or one entire offer. Both coordinates
// of that offer travel together. Negative values mean no reliable bound.
using Amount = std::array<std::int32_t, 2>;
using Source = std::array<Amount, 2>;
enum class Answer { unknown, insufficient, possible };
struct Result {
    Answer answer = Answer::unknown;
    unsigned joins = 0, probes = 0, comparisons = 0, copies = 0;
    unsigned charges() const noexcept { return joins + probes; }
};

namespace detail {

using Point = std::array<std::int64_t, 2>;

inline bool covers(const Amount& a, const Amount& b) noexcept {
    return a[0] >= b[0] && a[1] >= b[1];
}

// A single extreme is enough on each side. Keep one index to that point,
// then remove it in constant space and find the next only when needed.
template<unsigned Axis, unsigned Capacity>
struct Group {
    std::array<Point, Capacity> points;
    unsigned count = 0, best = 0;

    void select(Result& work) noexcept {
        best = 0;
        for (unsigned i = 1; i < count; ++i) {
            ++work.comparisons;
            if (points[i][Axis] > points[best][Axis]) best = i;
        }
    }

    void discard(Result& work) noexcept {
        if (best != --count) {
            points[best] = points[count];
            ++work.copies;
        }
        select(work);
    }

    void expand(std::span<const Source> input, Result& work) noexcept {
        for (const auto& source : input) {
            ++work.comparisons;
            const bool first = covers(source[0], source[1]);
            if (!first) ++work.comparisons;
            const bool second = !first && covers(source[1], source[0]);
            const bool both = !first && !second;
            const auto& a = source[second ? 1 : 0];
            const auto& b = source[1];
            if (!count) {
                points[0][0] = a[0];
                points[0][1] = a[1];
                if (both) {
                    points[1][0] = b[0];
                    points[1][1] = b[1];
                }
                count = both ? 2 : 1;
                work.copies += count;
                continue;
            }
            for (unsigned i = 0; i < count; ++i) {
                if (both) {
                    points[count + i][0] = points[i][0] + b[0];
                    points[count + i][1] = points[i][1] + b[1];
                    ++work.joins;
                }
                points[i][0] += a[0];
                points[i][1] += a[1];
                ++work.joins;
            }
            if (both) count *= 2;
        }
        select(work);
    }
};

} // namespace detail

// Exact for the supplied offers. If these are upper bounds for an application,
// only "insufficient" rules anything out, and only when every effect is covered.
inline Result evaluate(std::span<const Source> input, const Amount& need) noexcept {
    Result work;
    if (input.size() > 7 || need[0] < 0 || need[1] < 0) return work;
    for (const auto& source : input)
        for (const auto& a : source)
            if (a[0] < 0 || a[1] < 0) return work;

    work.answer = Answer::insufficient;
    if (!need[0] && !need[1]) {
        work.answer = Answer::possible;
        return work;
    }
    if (input.empty()) return work;
    if (input.size() == 1) {
        for (const auto& a : input.front()) {
            ++work.probes;
            if (detail::covers(a, need)) {
                work.answer = Answer::possible;
                break;
            }
        }
        return work;
    }
    if (!need[0] || !need[1]) {
        const unsigned axis = need[0] ? 0 : 1;
        std::int64_t total = 0;
        for (const auto& source : input) {
            total += std::max(source[0][axis], source[1][axis]);
            ++work.comparisons;
        }
        work.joins = static_cast<unsigned>(input.size()) - 2;
        ++work.probes; // Last addition and comparison are one probe.
        if (total >= need[axis]) work.answer = Answer::possible;
        return work;
    }

    // Nonnegative offers dominate skipping. At most (4+8)+(4+8+16)
    // joins from disjoint sources and (8+16-1) tests. No pair scratch.
    const auto half = input.size() / 2;
    detail::Group<0, 8> left;
    detail::Group<1, 16> right;
    left.expand(input.first(half), work);
    right.expand(input.subspan(half), work);
    while (left.count && right.count) {
        const auto& a = left.points[left.best];
        const auto& b = right.points[right.best];
        ++work.probes;
        if (a[0] + b[0] < need[0]) {
            right.discard(work); // No remaining left partner can help b.
        } else if (a[1] + b[1] < need[1]) {
            left.discard(work);  // No remaining right partner can help a.
        } else {
            work.answer = Answer::possible;
            break;
        }
    }
    return work;
}

} // namespace ew4::algorithms::cover
