#pragma once

#include "graph.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <type_traits>
#include <stdexcept>
#include <vector>

namespace ew4::algorithms {

// A path in an ordered, bounded traversal. The caller owns the layout of a
// stored record and the transition (including whether an overspend is legal).
struct LegLabel {
    int vertex, parent, remaining;
};

namespace leg_detail {
// Both the path builder and the fixed-storage frontier preserve encounter
// order. Evaluate a transition only when it could improve a pending label.
template<class Price>
auto improve(bool known, bool eligible, int prior, int available, bool nonincreasing, Price& price) {
    using Result = decltype(price());
    if (known && nonincreasing && (!eligible || prior >= available)) return Result{};
    auto next = price();
    if (next && known && (!eligible || prior >= *next)) return Result{};
    return next;
}
} // namespace leg_detail

class OrderedLeg {
    Marks seen_;
    std::vector<int> index_;
  public:
    // Enumerate in domain order. emit(v, transition) evaluates the transition
    // lazily. It returns an optional residual budget. Changes may improve a
    // pending record in place but cannot reopen an expanded record. This is
    // deliberately not a shortest-path algorithm. Return true on truncation.
    template<class Record, class Inspect, class Store, class Expand>
    bool run(int count, int start, int budget, std::size_t capacity, bool nonincreasing,
             std::vector<Record>& records, Inspect inspect, Store store, Expand expand) {
        records.clear();
        seen_.reset(count);
        if (!seen_.valid(start) || capacity == 0) throw std::invalid_argument("invalid traversal source or capacity");
        if (index_.size() < static_cast<std::size_t>(count)) index_.resize(count);
        records.push_back(store(LegLabel{start, -1, budget}, -1));
        seen_.mark(start);
        index_[start] = 0;
        bool truncated = false;
        for (std::size_t head = 0; head < records.size(); ++head) {
            const LegLabel current = inspect(records[head]); // appends may relocate the vector
            expand(current, head == 0, [&](int v, auto transition) {
                if (!seen_.valid(v)) return;
                const int i = seen_.contains(v) ? index_[v] : -1;
                const bool pending = i >= 0 && static_cast<std::size_t>(i) > head;
                const int old = pending ? inspect(records[i]).remaining : 0;
                const auto left = leg_detail::improve(i >= 0, pending, old, current.remaining,
                                                      nonincreasing, transition);
                if (!left) return;
                if (i < 0 && records.size() == capacity) {
                    truncated = true;
                    return;
                }
                const auto next = store(LegLabel{v, static_cast<int>(head), *left}, current.vertex);
                if (i >= 0) {
                    records[i] = next;
                } else {
                    seen_.mark(v);
                    index_[v] = static_cast<int>(records.size());
                    records.push_back(next);
                }
            });
        }
        return truncated;
    }
};

// A small graph needs balances and reachability but no parent chains.
// One queued entry per vertex. The adapter may allow a strictly improved
// closed label to re-enter. Transitions never increase the current balance.
enum class Revisit { pending_only, reopen };

template<int Capacity, class Balance = int>
class FixedReach {
    static_assert(Capacity > 0 && Capacity <= 256);
    static_assert(std::is_integral_v<Balance> && std::is_signed_v<Balance> && sizeof(Balance) <= sizeof(int));
    enum class Status : std::uint8_t { unseen, pending, closed };
    std::array<Balance, Capacity> left_;
    std::array<Status, Capacity> state_{};

  public:
    bool reached(int v) const noexcept {
        return v >= 0 && v < Capacity && state_[v] != Status::unseen;
    }
    std::optional<Balance> remaining(int v) const noexcept {
        if (!reached(v)) return {};
        return left_[v];
    }

    // expand(vertex, remaining, emit) supplies edges in domain order.
    // emit(to, transition) calls transition() for an optional new balance.
    template<class Expand>
    void run(int count, int start, Balance budget, Revisit revisit, Expand expand) {
        state_.fill(Status::unseen);
        if (count > Capacity || start < 0 || start >= count) throw std::invalid_argument("invalid local graph");
        std::array<std::uint8_t, Capacity> queue;
        int head = 0, tail = 0, size = 0;
        auto set = [&](int v, Balance value) {
            left_[v] = value;
            if (state_[v] == Status::pending) return;
            state_[v] = Status::pending;
            queue[tail] = static_cast<std::uint8_t>(v);
            tail = (tail + 1) % Capacity;
            ++size;
        };
        set(start, budget);
        while (size > 0) {
            const int current = queue[head];
            head = (head + 1) % Capacity;
            --size;
            state_[current] = Status::closed;
            const auto available = left_[current];
            expand(current, available, [&](int v, auto price) {
                if (v < 0 || v >= count) return;
                const bool known = state_[v] != Status::unseen;
                const bool eligible = state_[v] == Status::pending || revisit == Revisit::reopen;
                const auto next = leg_detail::improve(known, eligible, known ? left_[v] : 0, available, true, price);
                if (!next) return;
                if (*next > available || *next < std::numeric_limits<Balance>::min())
                    throw std::invalid_argument("invalid local transition balance");
                set(v, static_cast<Balance>(*next));
            });
        }
    }
};

struct PeriodLabel {
    int vertex, parent, period, remaining;
};

struct ArcCost {
    int cost = -1; // negative means inaccessible
    bool needs_exact = false;
};

class PeriodPaths {
    std::vector<PeriodLabel> labels_;
    std::vector<int> stops_, frontier_;
    std::map<int, int> best_;
    int horizon_ = 0, expanded_ = 0;

    void start(int source, int allowance, int horizon) {
        horizon_ = horizon;
        expanded_ = 0;
        labels_.clear();
        labels_.reserve(256);
        stops_.clear();
        best_.clear();
        labels_.push_back({source, -1, 0, allowance});
        best_.emplace(source, 0);
        frontier_.assign(1, 0);
    }

  public:
    // A workspace recycles storage across completed calls, never a path, a
    // reachability result, or data from a previous observer.
    struct Workspace {
        Marks settled, seen;
        std::vector<int> left;
    };

    void reset(int source, int allowance, int horizon) {
        start(source, allowance, horizon);
    }
    bool pending() const { return expanded_ < horizon_ && !frontier_.empty(); }
    int expanded() const { return expanded_; }
    const PeriodLabel& label(int i) const { return labels_.at(i); }
    const std::vector<int>& stops() const { return stops_; }

    int index(int vertex) const {
        const auto it = best_.find(vertex);
        return it == best_.end() ? -1 : it->second;
    }
    std::vector<int> path(int idx) const {
        std::vector<int> result;
        for (int i = idx; i >= 0; i = label(i).parent) result.push_back(label(i).vertex);
        std::reverse(result.begin(), result.end());
        return result;
    }
    // Prefer earlier arrivals, larger residual budgets, then stable vertex order.
    template<class Accept>
    int best(Accept accept) const {
        int chosen = -1;
        for (int i : stops_) {
            const auto& a = labels_[i];
            if (!accept(a.vertex)) continue;
            if (chosen >= 0) {
                const auto& b = labels_[chosen];
                if (a.period > b.period || (a.period == b.period &&
                    (a.remaining < b.remaining || (a.remaining == b.remaining && a.vertex >= b.vertex)))) continue;
            }
            chosen = i;
        }
        return chosen;
    }

    // Caller certifies a positive lower bound and that no single-period
    // capacity can bind. Only stops are settled across periods. Transit
    // vertices remain usable. A failed attempt restores the exact root.
    template<class Expand, class Stop>
    bool uniform(Workspace& work, int count, int minimum, Expand expand, Stop stop) {
        if (labels_.empty() || expanded_ != 0 || horizon_ <= 0 || minimum <= 0) return false;
        const int source = labels_[0].vertex, allowance = labels_[0].remaining;
        work.settled.reset(count);
        if (!work.settled.valid(source) || allowance < minimum) return false;
        work.settled.mark(source);
        if (work.left.size() < static_cast<std::size_t>(count)) work.left.resize(count);
        int observed = -1;
        std::vector<int> queue, next;
        next.reserve(128);
        queue.reserve(256);
        for (int t = 1; t <= horizon_ && !frontier_.empty(); ++t) {
            work.seen.reset(count);
            next.clear();
            queue.clear();
            bool safe = true;
            auto visit = [&](int u, int remaining) {
                expand(labels_[u].vertex, [&](int v, auto get_cost) {
                    if (!safe || !work.settled.valid(v) || work.settled.contains(v)) return;
                    const ArcCost arc = get_cost();
                    if (arc.cost < 0) return;
                    if (observed < 0) observed = arc.cost;
                    if (arc.needs_exact || arc.cost < minimum || arc.cost != observed || arc.cost > allowance) {
                        safe = false;
                        return;
                    }
                    if (arc.cost > remaining) return;
                    const int left = remaining - arc.cost;
                    if (work.seen.contains(v)) {
                        if (work.left[v] < left) safe = false;
                        return;
                    }
                    const int id = static_cast<int>(labels_.size());
                    labels_.push_back({v, u, t, left});
                    work.seen.mark(v);
                    work.left[v] = left;
                    if (stop(v)) {
                        work.settled.mark(v);
                        best_.emplace(v, id);
                        stops_.push_back(id);
                        next.push_back(id);
                    }
                    if (left >= minimum) queue.push_back(id);
                });
                return safe;
            };
            for (int u : frontier_) {
                if (!visit(u, allowance)) {
                    start(source, allowance, horizon_);
                    return false;
                }
            }
            for (std::size_t head = 0; head < queue.size(); ++head) {
                const int u = queue[head];
                if (!visit(u, labels_[u].remaining)) {
                    start(source, allowance, horizon_);
                    return false;
                }
            }
            frontier_.swap(next);
        }
        expanded_ = horizon_;
        frontier_.clear();
        return true;
    }

    // The domain returns the *same* ordered records its one-period command
    // query would produce. It decides where a budget may renew. A parent is
    // always earlier in its own leg. An exact leg can be consumed lazily.
    template<class Leg, class Inspect, class Stop>
    void advance(Leg leg, Inspect inspect, Stop stop) {
        if (!pending()) {
            expanded_ = horizon_;
            return;
        }
        const int t = expanded_ + 1;
        std::vector<int> next, path;
        next.reserve(frontier_.size() * 3 + 16);
        for (int origin : frontier_) {
            const auto& local = leg(labels_[origin].vertex);
            for (std::size_t i = 1; i < local.size(); ++i) {
                const LegLabel end = inspect(local[i]);
                if (!stop(end.vertex)) continue;
                const auto it = best_.find(end.vertex);
                if (it != best_.end()) {
                    const auto& prior = labels_[it->second];
                    if (prior.period < t || (prior.period == t && prior.remaining >= end.remaining)) continue;
                }
                path.clear();
                for (int j = static_cast<int>(i); j > 0;) {
                    path.push_back(j);
                    const int parent = inspect(local[j]).parent;
                    if (parent < 0 || parent >= j) throw std::invalid_argument("invalid leg predecessor");
                    j = parent;
                }
                int link = origin;
                for (auto p = path.rbegin(); p != path.rend(); ++p) {
                    const auto step = inspect(local[*p]);
                    labels_.push_back({step.vertex, link, t, step.remaining});
                    link = static_cast<int>(labels_.size()) - 1;
                }
                if (it == best_.end()) {
                    best_.emplace(end.vertex, link);
                    stops_.push_back(link);
                    next.push_back(link);
                } else {
                    const int old = it->second;
                    it->second = link;
                    for (auto* ids : {&stops_, &next}) {
                        const auto pos = std::find(ids->begin(), ids->end(), old);
                        if (pos != ids->end()) *pos = link;
                    }
                }
            }
        }
        frontier_.swap(next);
        expanded_ = t;
    }
};

} // namespace ew4::algorithms
