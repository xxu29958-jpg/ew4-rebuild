#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace ew4::algorithms {

// Contiguous vertex indices. A caller supplies exactly the allowed outgoing
// edges and decides which of these edges can be traversed in both directions.
template<class Enabled, class Expand>
std::vector<int> components(int count, Enabled enabled, Expand mutual, std::size_t reserve) {
    std::vector<int> label(static_cast<std::size_t>(std::max(0, count)), -1);
    std::vector<int> queue;
    queue.reserve(reserve);
    int next = 0;
    for (int start = 0; start < count; ++start) {
        if (label[start] >= 0 || !enabled(start)) continue;
        queue.clear();
        queue.push_back(start);
        label[start] = next;
        for (std::size_t i = 0; i < queue.size(); ++i) {
            mutual(queue[i], [&](int v) {
                if (v < 0 || v >= count || label[v] >= 0 || !enabled(v)) return;
                label[v] = next;
                queue.push_back(v);
            });
        }
        ++next;
    }
    return label;
}

// Multi-source directed BFS. The callback returns true at the first goal so
// an adapter can stop enumerating neighbors without reading unrelated data.
template<class Source, class Expand, class Goal>
bool any_reachable(int count, std::span<const int> seeds, Source admissible, Expand expand, Goal goal) {
    if (count <= 0 || seeds.empty()) return false;
    std::vector<std::uint8_t> seen(static_cast<std::size_t>(count));
    std::vector<int> queue;
    queue.reserve(seeds.size() + 64);
    bool found = false;
    auto visit = [&](int v) {
        if (found || v < 0 || v >= count || seen[v]) return found;
        if (goal(v)) {
            found = true;
            return true;
        }
        seen[v] = 1;
        queue.push_back(v);
        return false;
    };
    for (int v : seeds)
        if (v >= 0 && v < count && admissible(v) && visit(v)) return true;
    for (std::size_t i = 0; i < queue.size() && !found; ++i) expand(queue[i], visit);
    return found;
}

// New epochs reuse storage, never a previous result. A resized or wrapped
// workspace starts with no marked vertices.
class Marks {
    std::vector<std::uint32_t> stamps_;
    std::uint32_t epoch_ = 0;
    int count_ = 0;
  public:
    void reset(int count) {
        count_ = std::max(0, count);
        if (static_cast<std::size_t>(count_) > stamps_.size()) stamps_.resize(count_);
        if (++epoch_ == 0) {
            std::fill(stamps_.begin(), stamps_.end(), 0);
            epoch_ = 1;
        }
    }
    bool valid(int v) const noexcept { return v >= 0 && v < count_; }
    bool contains(int v) const noexcept { return valid(v) && stamps_[v] == epoch_; }
    void mark(int v) noexcept { stamps_[v] = epoch_; }
};

// Accumulate radius masks for disjoint regions using the same scratch queue.
template<class Expand>
void mark_radius(Marks& marks, std::vector<std::pair<int, int>>& queue,
                 std::span<const int> seeds, int radius, Expand expand) {
    queue.clear();
    auto offer = [&](int v, int d) {
        if (!marks.valid(v) || marks.contains(v)) return;
        marks.mark(v);
        queue.emplace_back(v, d);
    };
    for (int s : seeds) offer(s, 0);
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto [v, distance] = queue[i];
        if (distance < radius) expand(v, [&](int u) { offer(u, distance + 1); });
    }
}

// Each edge consumes one unit of influence. A source of strength 1 affects
// only itself. A vertex can appear in several descending bands.
template<int Maximum, class Sources, class Expand>
std::vector<std::uint8_t> propagate_max(int count, Sources sources, Expand expand) {
    static_assert(Maximum > 0 && Maximum <= 255);
    std::vector<std::uint8_t> signal(static_cast<std::size_t>(std::max(0, count)), 0);
    std::array<std::vector<int>, Maximum + 1> bands;
    sources([&](int v, int power) {
        if (v < 0 || v >= count || power <= 0) return;
        power = std::min(power, Maximum);
        signal[v] = std::max(signal[v], static_cast<std::uint8_t>(power));
        if (power > 1) bands[power].push_back(v);
    });
    for (int level = Maximum; level > 1; --level) {
        for (int v : bands[level]) {
            expand(v, [&](int u) {
                if (u < 0 || u >= count || signal[u] >= level - 1) return;
                signal[u] = static_cast<std::uint8_t>(level - 1);
                bands[level - 1].push_back(u);
            });
        }
    }
    return signal;
}

// Positive-cost Dijkstra with a paid distance limit and a separate settled
// vertex limit. Ties settle by vertex index. Reuse one workspace sequentially.
// The returned view expires at the next call on this instance.
class BoundedDistances {
    using Pair = std::pair<int, int>;
    Marks seen_;
    std::vector<int> best_;
    std::vector<Pair> heap_;
    std::vector<Pair> settled_;
  public:
    template<class Expand>
    std::span<const Pair> calculate(int count, int source, int budget, std::size_t limit, Expand expand) {
        heap_.clear();
        settled_.clear();
        seen_.reset(count);
        if (!seen_.valid(source) || budget < 0 || !limit) return {};
        if (best_.size() < static_cast<std::size_t>(count)) best_.resize(count);
        settled_.reserve(std::min(limit, static_cast<std::size_t>(count)));
        auto improve = [&](int v, int cost) {
            if (seen_.contains(v) && best_[v] <= cost) return;
            seen_.mark(v);
            best_[v] = cost;
            heap_.emplace_back(cost, v);
            std::push_heap(heap_.begin(), heap_.end(), std::greater<Pair>{});
        };
        improve(source, 0);
        while (!heap_.empty() && settled_.size() < limit) {
            std::pop_heap(heap_.begin(), heap_.end(), std::greater<Pair>{});
            const auto [cost, v] = heap_.back();
            heap_.pop_back();
            if (best_[v] != cost) continue;
            settled_.emplace_back(v, cost);
            if (cost >= budget) continue;
            expand(v, [&](int u, int step) {
                if (seen_.valid(u) && step > 0 && step <= budget - cost) improve(u, cost + step);
            });
        }
        return settled_;
    }
};

} // namespace ew4::algorithms
