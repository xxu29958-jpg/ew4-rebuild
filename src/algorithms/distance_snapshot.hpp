#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <queue>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ew4::algorithms {

// Offline counterfactual queries from ONE immutable authorized graph.
// Per-edge identity is its position in the original list, including closed
// and parallel edges. Costs are nonnegative integers, or -1 for a closure.
// Paths have no other resources or effects. Expand the vertex representation
// first when feasibility depends on history. Never use a result as a route.
template<class Scope>
class DistanceSnapshot {
public:
    struct Context {
        Scope scope;
        int source;
        int budget;
        bool operator==(const Context&) const = default;
    };
    struct Edge { int from, to, cost; };
    struct Change { std::size_t edge; int cost; };
    struct Result {
        // -1 means no path within the budget. It says nothing about
        // paths outside the declared model or about that endpoint's value.
        std::vector<int> distance;
        std::size_t invalidated = 0;
        std::size_t scanned = 0;
        std::size_t settled = 0;
    };

    DistanceSnapshot(Context context, int vertices, std::vector<Edge> edges)
        : context_(std::move(context)), edges_(std::move(edges)) {
        if (vertices < 1 || context_.source < 0 || context_.source >= vertices || context_.budget < 0)
            throw std::invalid_argument("invalid graph scope");
        outgoing_.head.assign(vertices, edges_.size());
        incoming_.head.assign(vertices, edges_.size());
        outgoing_.next.resize(edges_.size());
        incoming_.next.resize(edges_.size());
        first_child_.assign(vertices, -1);
        sibling_.assign(vertices, -1);
        parent_.assign(vertices, edges_.size());
        for (std::size_t i = edges_.size(); i > 0; --i) {
            const auto& [from, to, cost] = edges_[i-1];
            if (!valid(from) || !valid(to) || cost < -1)
                throw std::invalid_argument("invalid edge");
            outgoing_.prepend(from, i-1);
            incoming_.prepend(to, i-1);
        }
        // Record only strict improvements. Parents have been settled at
        // discovery, so even zero-cost cycles cannot form a parent cycle.
        base_.distance.assign(vertices, -1);
        base_.distance[context_.source] = 0;
        Queue heap;
        heap.emplace(0, context_.source);
        propagate(base_, heap, {}, {}, &parent_);
        for (int v = 0; v < vertices; ++v) {
            if (parent_[v] == edges_.size()) continue;
            int& first = first_child_[edges_[parent_[v]].from];
            sibling_[v] = std::exchange(first, v);
        }
    }

    const Result& base() const { return base_; }

    // Changes are relative to base(), never the preceding call. Scope
    // includes all other dependencies (rules, view, rights, graph version,
    // unit state and clock). A mismatch asks the adapter to rebuild.
    std::optional<Result> revise(const Context& context, std::span<const int> closed,
                                 std::span<const Change> changes = {}) const {
        if (!(context == context_)) return std::nullopt;
        Result result{base_.distance};
        if (closed.empty() && changes.empty()) return result;
        std::vector<std::uint8_t> blocked(first_child_.size());
        std::vector<int> affected;
        const auto invalidate = [&](int v) {
            if (result.distance[v] >= 0) {
                affected.push_back(v);
                result.distance[v] = -1;
            }
        };
        for (int v : closed) {
            if (!valid(v) || blocked[v] || v == context_.source)
                throw std::invalid_argument("invalid blocked vertex");
            blocked[v] = 1;
            invalidate(v);
        }
        std::vector<int> override_cost;
        if (!changes.empty()) override_cost.assign(edges_.size(), unchanged);
        for (const auto& [id, cost] : changes) {
            if (id >= edges_.size() || cost < -1 || override_cost[id] != unchanged)
                throw std::invalid_argument("invalid or repeated edge update");
            override_cost[id] = cost;
            const auto& edge = edges_[id];
            if (parent_[edge.to] == id && (cost < 0 || cost > edge.cost)) invalidate(edge.to);
        }
        if (affected.empty() && changes.empty()) return result;
        for (std::size_t k = 0; k < affected.size(); ++k)
            for (int v = first_child_[affected[k]]; v != -1; v = sibling_[v]) invalidate(v);
        result.invalidated = affected.size();

        // Every retained old witness is feasible. Seed the cut from those
        // witnesses, and every opened or cheaper edge. Then propagate only
        // improvements. In a mixed update a previously intact vertex can
        // still improve, so it must not be permanently marked settled.
        Queue heap;
        const auto seed = [&](std::size_t id) {
            relax(result, heap, id, blocked, override_cost, nullptr);
        };
        for (int v : affected)
            if (!blocked[v])
                incoming_.visit(v, seed);
        for (const auto& [id, cost] : changes) {
            const auto& e = edges_[id];
            if (cost >= 0 && (e.cost < 0 || cost < e.cost)) seed(id);
        }
        propagate(result, heap, blocked, override_cost, nullptr);
        return result;
    }

private:
    static constexpr int unchanged = -2;
    using Entry = std::pair<int, int>;
    using Queue = std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>>;
    Context context_;
    std::vector<Edge> edges_;
    // Flat links avoid one allocation for every nonempty adjacency list.
    struct Index {
        std::vector<std::size_t> head, next;
        void prepend(int v, std::size_t id) { next[id] = std::exchange(head[v], id); }
        template<class Emit>
        void visit(int v, Emit emit) const {
            for (auto id = head[v]; id != next.size(); id = next[id]) emit(id);
        }
    };
    Index outgoing_, incoming_;
    std::vector<int> first_child_, sibling_;
    std::vector<std::size_t> parent_;
    Result base_;

    bool valid(int v) const { return v >= 0 && static_cast<std::size_t>(v) < first_child_.size(); }

    void relax(Result& result, Queue& heap, std::size_t id, std::span<const std::uint8_t> blocked,
               std::span<const int> costs, std::vector<std::size_t>* parent) const {
        ++result.scanned;
        const auto& e = edges_[id];
        if (!blocked.empty() && blocked[e.to]) return;
        const int start = result.distance[e.from];
        const int cost = costs.empty() || costs[id] == unchanged ? e.cost : costs[id];
        if (start < 0 || cost < 0 || cost > context_.budget - start) return;
        const int next = start + cost;
        auto& d = result.distance[e.to];
        if (d >= 0 && d <= next) return;
        d = next;
        if (parent) (*parent)[e.to] = id;
        heap.emplace(next, e.to);
    }

    void propagate(Result& result, Queue& heap, std::span<const std::uint8_t> blocked,
                   std::span<const int> costs, std::vector<std::size_t>* parent) const {
        while (!heap.empty()) {
            const auto [cost, v] = heap.top();
            heap.pop();
            if (result.distance[v] != cost) continue;
            ++result.settled;
            outgoing_.visit(v, [&](auto id) { relax(result, heap, id, blocked, costs, parent); });
        }
    }
};

} // namespace ew4::algorithms
