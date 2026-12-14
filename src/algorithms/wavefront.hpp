#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace ew4::algorithms {

namespace detail {
// Each vertex belongs to at most one bucket. Edge lengths lie in [1, Step].
template<std::size_t Capacity, int Step>
struct DialBuckets {
    static constexpr int period = Step + 1;
    std::array<int, period> head{};
    std::array<int, Capacity> prev{}, next{};
    int size = 0;
    DialBuckets() { head.fill(-1); }
    void erase(int vertex, int distance) noexcept {
        if (prev[vertex] >= 0) next[prev[vertex]] = next[vertex];
        else head[distance % period] = next[vertex];
        if (next[vertex] >= 0) prev[next[vertex]] = prev[vertex];
        --size;
    }
    void insert(int vertex, int distance) noexcept {
        auto& first = head[distance % period];
        prev[vertex] = -1;
        next[vertex] = first;
        if (first >= 0) prev[first] = vertex;
        first = vertex;
        ++size;
    }
};
} // namespace detail

// Reverse shortest paths with integer edge costs, no heap allocation. The
// adapter supplies incoming edges and its tie key. It may accumulate additional
// path data on improvement. A negative distance denotes an unreachable node.
// Ignore the output on failure (invalid vertex count, target or step bound).
template<int Step, class Node, std::size_t Capacity, class Incoming, class Key, class Settled>
bool reverse_dial(std::array<Node, Capacity>& nodes, int count, int target, Incoming incoming,
                  Key key, Settled settled) {
    static_assert(Step > 0 && Capacity <= std::numeric_limits<int>::max() / Step);
    if (target < 0 || target >= count || static_cast<std::size_t>(count) > Capacity) return false;
    for (int i = 0; i < count; ++i) nodes[i].distance = nodes[i].parent = -1;
    nodes[target].distance = 0;
    detail::DialBuckets<Capacity, Step> queue;
    queue.insert(target, 0);
    for (int distance = 0; queue.size; ++distance) {
        auto& head = queue.head[distance % queue.period];
        while (head >= 0) {
            const int end = head;
            queue.erase(end, distance);
            settled(end, distance);
            bool valid = true;
            incoming(end, [&](int v, int cost, auto&& improved) {
                if (v < 0 || v >= count || cost <= 0 || cost > Step) {
                    valid = false;
                    return;
                }
                const int trial = distance + cost;
                auto& node = nodes[v];
                if (node.distance >= 0 && trial >= node.distance) {
                    if (trial != node.distance || key(end) >= key(node.parent)) return;
                } else {
                    if (node.distance >= 0) queue.erase(v, node.distance);
                    queue.insert(v, trial);
                }
                node.distance = trial;
                node.parent = end;
                improved(node, std::as_const(nodes[end]));
            });
            if (!valid) return false;
        }
    }
    return true;
}

template<class Weights, class Starts, class Ends, class Potential>
std::int64_t potential_delta(int count, int scale, const Weights& weights, const Starts& starts,
                             const Ends& ends, Potential potential) noexcept {
    std::int64_t delta = 0;
    for (int i = 0; i < count; ++i)
        delta += weights[i] * (static_cast<std::int64_t>(potential(ends[i])) - potential(starts[i]));
    return scale * delta;
}

inline std::int64_t scaled_rank(int base, int weight, int scale, int quantum, std::int64_t delta) noexcept {
    if (base == std::numeric_limits<int>::min()) return std::numeric_limits<std::int64_t>::min();
    if (!weight || !scale) return base;
    return std::int64_t{base} * weight * quantum + delta;
}

} // namespace ew4::algorithms
