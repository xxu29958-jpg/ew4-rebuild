#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace ew4::algorithms {

// One complete authorized observation, up to 64 joint conditions in caller
// order. No probability or independence assumptions. Each condition is an
// independent shortest-walk query. Arrival constraints are upper bounds on
// the accumulated nonnegative cost, including the source price. Any extra
// state relevant to future transitions must already be in the vertex.
//
// A bit absent from an offer, arc or vertex is closed in that condition.
// Never encode unknown permissions or an incomplete graph as closed.
class ConditionalPaths {
public:
    using Mask = std::uint64_t;
    struct Band {
        Mask conditions;
        int cost;
    };

    class Result {
    public:
        Mask reached(int vertex) const {
            return reached_.at(static_cast<std::size_t>(vertex));
        }

        // All conditions attaining exactly this minimum, including ties
        // among offers or parallel edges. Lanes keep their original indices.
        Mask at_cost(int vertex, int cost) const {
            if (cost < 0 || cost > budget_) throw std::out_of_range("cost outside query");
            (void)reached(vertex);
            return by_cost_[index(vertex, cost)];
        }

        std::optional<int> distance(int vertex, int condition) const {
            if (condition < 0 || condition >= count_) throw std::out_of_range("unknown condition");
            const Mask bit = Mask{1} << condition;
            if (!(reached(vertex) & bit)) return {};
            for (int c = 0; c <= budget_; ++c)
                if (by_cost_[index(vertex, c)] & bit) return c;
            throw std::logic_error("incomplete distance label");
        }

        // ID returned by source() or edge(). A last step can be on a
        // zero-cost cycle. This is not a certificate for a simple path.
        Mask last(std::size_t id) const {
            if (!last_) throw std::logic_error("last steps not requested");
            return last_->at(id);
        }

    private:
        friend class ConditionalPaths;
        Result(int vertices, int count, int budget, std::size_t cells)
            : count_(count), budget_(budget), reached_(vertices), by_cost_(cells) {}

        std::size_t index(int v, int c) const {
            return static_cast<std::size_t>(c) * reached_.size() + static_cast<std::size_t>(v);
        }

        int count_, budget_;
        std::vector<Mask> reached_, by_cost_;
        std::optional<std::vector<Mask>> last_;
    };

    explicit ConditionalPaths(int vertices, int conditions, int budget)
        : vertices_(vertices), count_(conditions), budget_(budget) {
        if (vertices < 1 || conditions < 1 || conditions > 64 || budget < 0 ||
            budget == std::numeric_limits<int>::max())
            throw std::invalid_argument("invalid conditional graph size");
        all_ = ~Mask{} >> (64 - conditions);
        allowed_.resize(vertices);
        first_zero_.assign(vertices, none);
        first_positive_.assign(vertices, none);
    }

    Mask all() const { return all_; }

    // Multiple nonoverlapping bands are allowed per vertex, per quote and
    // per edge. Distinct calls to source or edge always get distinct IDs.
    void allow(int v, Band ceiling) {
        check_vertex(v);
        check_band(ceiling, allowed_[v]);
        caps_.push_back({v, ceiling});
        allowed_[v] |= ceiling.conditions;
    }
    std::size_t source(int v, std::span<const Band> prices) {
        return add(-1, v, prices);
    }
    std::size_t edge(int u, int v, std::span<const Band> prices) {
        check_vertex(u);
        return add(u, v, prices);
    }
    std::size_t source(int v, Band price) { return source(v, std::span{&price, 1}); }
    std::size_t edge(int u, int v, Band price) { return edge(u, v, std::span{&price, 1}); }

    // No result means the complete workspace did not fit the requested
    // number of (vertex, cost) cells. An empty distance in a returned result
    // means that no permitted walk met this query's limits. Never publish
    // partial buckets. A caller can always fall back to scalar evaluation.
    std::optional<Result> solve(std::size_t max_cells, bool include_last = false) const {
        const std::size_t levels = static_cast<std::size_t>(budget_) + 1;
        if (levels > max_cells / static_cast<std::size_t>(vertices_)) return {};
        const auto cells = levels * static_cast<std::size_t>(vertices_);
        Result result(vertices_, count_, budget_, cells);
        std::vector<Mask> pending(cells);
        std::vector<Mask> open = allowed_;
        std::vector<std::vector<int>> buckets(levels);
        std::vector<std::size_t> expiry(levels, none);
        std::vector<std::size_t> link(caps_.size(), none);
        for (std::size_t i = 0; i < caps_.size(); ++i) {
            const int c = caps_[i].band.cost;
            if (c < budget_) {
                link[i] = expiry[c];
                expiry[c] = i;
            }
        }

        auto enqueue = [&](int vertex, int cost, Mask lanes) {
            lanes &= open[vertex] & ~result.reached_[vertex];
            if (!lanes) return;
            auto& word = pending[result.index(vertex, cost)];
            if (!word) buckets[cost].push_back(vertex);
            word |= lanes;
        };
        for (std::size_t i = first_source_; i != none; i = parts_[i].next) {
            const auto& t = parts_[i];
            if (t.price.cost <= budget_) enqueue(t.to, t.price.cost, t.price.conditions);
        }
        auto send = [&](std::size_t first, int c, Mask lanes) {
            for (auto i = first; i != none; i = parts_[i].next) {
                const auto& t = parts_[i];
                if (t.price.cost <= budget_ - c)
                    enqueue(t.to, c + t.price.cost, lanes & t.price.conditions);
            }
        };

        std::vector<int> layer;
        for (int c = 0; c <= budget_; ++c) {
            layer.clear();
            // A vertex may be woken more than once in a single zero-cost
            // closure. Only the new lanes propagate. Keep every settled bit.
            auto& queue = buckets[c];
            while (!queue.empty()) {
                const int v = queue.back();
                queue.pop_back();
                const auto index = result.index(v, c);
                const Mask delta = pending[index] & open[v] & ~result.reached_[v];
                pending[index] = 0;
                if (!delta) continue;
                result.reached_[v] |= delta;
                auto& arrived = result.by_cost_[index];
                if (!arrived) layer.push_back(v);
                arrived |= delta;
                send(first_zero_[v], c, delta);
            }
            // All equal-cost arrivals can now share positive relaxations.
            for (int v : layer) send(first_positive_[v], c, result.by_cost_[result.index(v, c)]);
            for (auto i = expiry[c]; i != none; i = link[i])
                open[caps_[i].vertex] &= ~caps_[i].band.conditions;
        }
        if (include_last) record_last(result);
        return result;
    }

private:
    static constexpr auto none = std::numeric_limits<std::size_t>::max();
    struct Cap { int vertex; Band band; };
    struct Part {
        int from, to;
        Band price;
        std::size_t id, next;
    };

    void check_vertex(int v) const {
        if (v < 0 || v >= vertices_) throw std::invalid_argument("unknown vertex");
    }
    void check_band(Band band, Mask used) const {
        if (band.cost < 0 || !band.conditions || (band.conditions & (~all_ | used)))
            throw std::invalid_argument("invalid or overlapping conditions");
    }

    std::size_t add(int from, int to, std::span<const Band> prices) {
        check_vertex(to);
        Mask seen{};
        for (const auto& price : prices) {
            check_band(price, seen);
            seen |= price.conditions;
        }
        if (ids_ == none || prices.size() > parts_.max_size() - parts_.size())
            throw std::length_error("too many path alternatives");
        auto i = parts_.size();
        parts_.resize(i + prices.size());
        for (const auto& price : prices) {
            auto& head = from < 0 ? first_source_ :
                         price.cost == 0 ? first_zero_[from] : first_positive_[from];
            parts_[i] = Part{from, to, price, ids_, head};
            head = i++;
        }
        return ids_++;
    }

    void record_last(Result& r) const {
        auto& last = r.last_.emplace(ids_, 0);
        for (const auto& t : parts_) {
            const int w = t.price.cost;
            if (w > budget_) continue;
            Mask test = t.price.conditions & r.reached_[t.to];
            if (t.from < 0) {
                last[t.id] |= test & r.by_cost_[r.index(t.to, w)];
                continue;
            }
            test &= r.reached_[t.from];
            for (int c = 0; test && c <= budget_ - w; ++c) {
                const Mask starts = test & r.by_cost_[r.index(t.from, c)];
                last[t.id] |= starts & r.by_cost_[r.index(t.to, c + w)];
                test &= ~starts;
            }
        }
    }

    int vertices_, count_, budget_;
    Mask all_{};
    std::size_t ids_{}, first_source_ = none;
    std::vector<Mask> allowed_;
    std::vector<std::size_t> first_zero_, first_positive_;
    std::vector<Cap> caps_;
    std::vector<Part> parts_;
};

} // namespace ew4::algorithms
