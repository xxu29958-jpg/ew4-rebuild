#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>

namespace ew4::algorithms {

// Necessary condition for a strict intermediate point of a walk of at
// most 'hops' edges to affect a site within 'radius' edges. The two
// distances must be lower bounds in an undirected relaxation. A positive
// answer is not a witness. Handle the endpoint's own effect separately.
constexpr bool possible_interior_effect(int hops, int from, int to, int radius) noexcept {
    if (hops < 0 || from < 0 || to < 0 || radius < 0) return true;
    return std::max(1, from - radius) <= hops - std::max(1, to - radius);
}

// Reverse search for ONE target with a cap on the accumulated price at
// each vertex. All fees are positive integers except the source price,
// which may be zero. The caller provides the complete incoming arcs of
// each expanded vertex and the cheapest available source at a vertex.
// A closed vertex must be excluded by the adapter (including as a source).
//
// A label is the maximum already paid on arrival for which a feasible
// suffix to the target exists. Extending a suffix backwards costs the
// original directed edge fee and intersects the predecessor cap. Each
// update is strictly below the current band, so popping a label seals it.
// Slots are local indices valid for this call. They need only be injective
// over the visited cone. Invalid slots, aliasing, interrupted expansion or
// reaching the work limit return nullopt, never an absence certificate.
//
// Work O(Capacity + Budget + scanned edges), fixed scratch, no heap.
// A negative result on a relaxation applies to all of its restrictions.
// A positive result there alone says nothing about an exact completion.
template<int Budget, int Capacity, class Index, class Ceiling, class Source, class Incoming>
std::optional<bool> has_connection(int target, int work_limit, Index index,
                                   Ceiling ceiling, Source source, Incoming incoming) {
    static_assert(Budget >= 0 && Budget < 255);
    static_assert(Capacity > 0 && Capacity <= std::numeric_limits<std::int16_t>::max());
    using Link = std::int16_t;
    struct Entry {
        int vertex;
        Link before, after;
    };
    std::array<Entry, Capacity> nodes;
    std::array<std::uint8_t, Capacity> label{}; // zero unseen, otherwise allowance + 1
    std::array<Link, Budget + 1> head;
    head.fill(-1);
    bool complete = true;
    auto offer = [&](int v, int limit) {
        if (!complete || v < 0) {
            complete = false;
            return;
        }
        const int i = index(v);
        if (i < 0 || i >= Capacity || (label[i] && nodes[i].vertex != v)) {
            complete = false;
            return;
        }
        const int level = std::min(limit, ceiling(v));
        if (level < 0) {
            complete = false;
            return;
        }
        const int old = label[i] - 1;
        if (old >= level) return;
        auto& entry = nodes[i];
        if (old >= 0) {
            // Strict improvements can only target vertices still queued.
            if (entry.before < 0) head[old] = entry.after;
            else nodes[entry.before].after = entry.after;
            if (entry.after >= 0) nodes[entry.after].before = entry.before;
        }
        entry = {v, -1, head[level]};
        if (entry.after >= 0) nodes[entry.after].before = static_cast<Link>(i);
        head[level] = static_cast<Link>(i);
        label[i] = static_cast<std::uint8_t>(level + 1);
    };
    if (work_limit <= 0) return {};
    offer(target, Budget);
    if (!complete) return {};
    for (int k = Budget; k >= 0; --k) {
        while (head[k] >= 0) {
            if (work_limit == 0) return {};
            --work_limit;
            const auto item = nodes[head[k]];
            head[k] = item.after;
            if (item.after >= 0) nodes[item.after].before = -1;
            const std::optional<int> price = source(item.vertex);
            if (price && *price < 0) return {};
            if (price && *price <= k) return true;
            if (!k) continue;
            const bool expanded = incoming(item.vertex, [&](int from, int fee) {
                if (fee <= 0 || from < 0) complete = false;
                else if (fee <= k) offer(from, k - fee);
            });
            if (!complete || !expanded) return {};
        }
    }
    return false;
}

} // namespace ew4::algorithms
