#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <numeric>
#include <span>
#include <vector>

namespace ew4::algorithms::replenishment {

// A single interchangeable good, independent purses, one shared spending
// ceiling. Prices and eligibility stay fixed within a quote. Any number
// of repetitions may be used. The objective is to cover demand at minimum
// cost, breaking ties by fewer transactions, then by stable iteration.
// Remaining balances can have different later uses: do not use this table
// to discard plans when those uses form part of the objective.
struct Lot {
    int quantity, price, key;
};

struct Purse {
    int cash;
    std::span<const Lot> lots;
};

enum class Status { unknown, insufficient, covered };

struct Receipt {
    Status status = Status::unknown;
    int cost = 0, operations = 0;
    int first = -1; // The caller's lot key. Requote after executing it.
    std::uint64_t comparisons = 0;
};

namespace detail {
struct Point {
    int cost = -1, count = 0, first = -1;
};

// Separately check each local debit and the aggregate ceiling. Subtract
// before adding, so INT_MAX is an available price and not a sentinel.
inline void relax(Point& best, Point a, Point b, int limit) noexcept {
    if (a.cost < 0 || b.cost < 0 || a.cost > limit - b.cost) return;
    const int price = a.cost + b.cost;
    const int count = a.count + b.count;
    if (best.cost < 0 || price < best.cost || (price == best.cost && count < best.count))
        best = {price, count, a.count ? a.first : b.first};
}
inline int quantum(std::span<const Purse> purses, int ceiling) noexcept {
    int g = 0;
    for (const auto& p : purses) {
        if (p.cash < 0) return -1;
        for (const auto& lot : p.lots) {
            if (lot.quantity <= 0 || lot.price < 0 || lot.key < 0) return -1;
            if (lot.price <= p.cash && lot.price <= ceiling) g = std::gcd(g, lot.quantity);
        }
    }
    return g;
}
} // namespace detail

// Each label is the cost of AT LEAST the specified amount. All reachable
// totals are multiples of g, so demand rounds up exactly once. Local labels
// satisfy L[q] = min_j(price[j] + L[max(q-size[j],0)]). Combine accounts
// with min-plus convolution. Overshoot needs no extra coordinate here.
// With m purses, l lots and D=ceil(demand/g), time O(l D + m D^2), space
// O(D). The limit counts scalar relaxations, not simulated transitions.
inline Receipt quote(int demand, int ceiling, std::span<const Purse> purses,
                     std::uint64_t limit = std::numeric_limits<std::uint64_t>::max(),
                     int columns = 65536) {
    Receipt result;
    if (demand < 0 || ceiling < 0) return result;
    if (!demand) return {Status::covered};
    const int g = detail::quantum(purses, ceiling);
    if (g < 0) return result;
    if (!g) return {Status::insufficient};
    const int n = 1 + (demand - 1) / g;
    if (n > columns || n == std::numeric_limits<int>::max() || static_cast<std::uint64_t>(n) > limit) return result;
    using detail::Point;
    std::vector<Point> best(n + 1), local(n + 1);
    best[0] = {0};
    bool prior = false;
    for (const auto& p : purses) {
        const int cap = std::min(ceiling, p.cash);
        if (std::none_of(p.lots.begin(), p.lots.end(), [cap](Lot l) { return l.price <= cap; })) continue;
        std::fill(local.begin(), local.end(), Point{});
        local[0] = {0};
        for (int i = 1; i <= n; ++i) {
            for (const auto& l : p.lots) {
                if (l.price > cap) continue;
                if (result.comparisons == limit) return result;
                ++result.comparisons;
                const int r = std::max(0, i - l.quantity / g);
                detail::relax(local[i], {l.price, 1, l.key}, local[r], cap);
            }
        }
        if (!prior) {
            best.swap(local);
            prior = true;
        } else {
            // Descend to keep the lower-indexed previous-purse values.
            for (int i = n; i > 0; --i) {
                for (int j = 1; j <= i && local[j].cost >= 0; ++j) {
                    if (result.comparisons == limit) return result;
                    ++result.comparisons;
                    detail::relax(best[i], best[i-j], local[j], ceiling);
                }
            }
        }
    }
    const auto& p = best[n];
    if (p.cost < 0) result.status = Status::insufficient;
    else result = {Status::covered, p.cost, p.count, p.first, result.comparisons};
    return result;
}

struct Relaxation {
    // For positive demand this test can only disprove coverage.
    // A finite lower bound is not a feasible purchase.
    Status status = Status::unknown;
    int price_floor = 0;
    std::uint64_t listings = 0;
};

// Unit-price relaxation with local balance cuts. Ignore excessive lots
// only when the caller disallows waste, in which case this routine can
// still be used as a weaker bound by allowing waste here. The original
// gross quantity (before discarding) is a multiple of the global gcd.
inline Relaxation relaxed_price(int demand, int ceiling, std::span<const Purse> purses,
                              int tickets = std::numeric_limits<int>::max()) noexcept {
    if (demand < 0 || ceiling < 0 || tickets < 0) return {};
    if (!demand) return {Status::covered};
    using Wide = std::int64_t;
    Wide price = 0, amount = 0;
    Wide left = demand;
    int g = 0, largest = 0, cheapest = std::numeric_limits<int>::max();
    Relaxation result;
    for (const auto& purse : purses) {
        if (purse.cash < 0) return {};
        const int cap = std::min(ceiling, purse.cash);
        Wide p = 0, q = 0;
        for (const auto& l : purse.lots) {
            ++result.listings;
            if (l.price < 0 || l.quantity <= 0 || l.key < 0) return {};
            if (l.price > cap) continue;
            g = std::gcd(g, l.quantity);
            largest = std::max(largest, l.quantity);
            cheapest = std::min(cheapest, l.price);
            if (!q || q * l.price < p * l.quantity) {
                p = l.price;
                q = l.quantity;
            }
        }
        if (!q) continue;
        left = p ? std::max<Wide>(0, left - cap * q / p) : 0;
        if (!amount || amount * p < price * q) {
            price = p;
            amount = q;
        }
    }
    if (left > 0 || Wide{largest} * tickets < demand) {
        result.status = Status::insufficient;
        return result;
    }
    const Wide required = (1 + (demand - 1) / g) * Wide{g};
    const Wide bound = std::max<Wide>(cheapest, (price * required + amount - 1) / amount);
    if (bound > ceiling) result.status = Status::insufficient;
    else result.price_floor = static_cast<int>(bound);
    return result;
}

// Variant with a hard number of transactions. Keep the count coordinate
// until after combining purses. Picking the cheapest unconstrained basket
// and testing its length would reject costlier but executable alternatives.
// With K allowed transactions, O(l D K + m D^2 K^2) time, O(D K) space.
inline Receipt quote_limited(int demand, int ceiling, std::span<const Purse> purses,
                             int tickets, std::uint64_t limit = std::numeric_limits<std::uint64_t>::max(),
                             int cells = 65536) {
    Receipt result;
    if (tickets < 0 || demand < 0 || ceiling < 0) return result;
    if (!demand) return {Status::covered};
    const int g = detail::quantum(purses, ceiling);
    if (g < 0) return result;
    if (!g || !tickets) return {Status::insufficient};
    const int n = 1 + (demand - 1) / g;
    // No minimal basket uses more than n lots, including free lots.
    if (tickets >= n) return quote(demand, ceiling, purses, limit, cells);
    const auto width = static_cast<std::int64_t>(n) + 1;
    const auto labels = width * (tickets + 1LL);
    if (labels > cells || static_cast<std::uint64_t>(n) * tickets > limit) return result;
    auto at = [width](int k, int i) { return static_cast<std::size_t>(k * width + i); };
    using detail::Point;
    std::vector<Point> best(static_cast<std::size_t>(labels)), local(best.size());
    for (int k = 0; k <= tickets; ++k) best[at(k, 0)] = {0};
    bool prior = false;
    for (const auto& p : purses) {
        const int cap = std::min(ceiling, p.cash);
        if (std::none_of(p.lots.begin(), p.lots.end(), [cap](Lot l) { return l.price <= cap; })) continue;
        std::fill(local.begin(), local.end(), Point{});
        for (int k = 0; k <= tickets; ++k) local[at(k, 0)] = {0};
        for (int k = 1; k <= tickets; ++k) {
            for (int i = 1; i <= n; ++i) {
                for (const auto& l : p.lots) {
                    if (l.price > cap) continue;
                    if (result.comparisons == limit) return result;
                    ++result.comparisons;
                    const int r = std::max(0, i - l.quantity / g);
                    detail::relax(local[at(k, i)], {l.price, 1, l.key}, local[at(k-1, r)], cap);
                }
            }
        }
        if (!prior) {
            best.swap(local);
            prior = true;
        } else {
            for (int k = tickets; k > 0; --k) {
                for (int i = 1; i <= n; ++i) {
                    for (int s = 1; s <= k; ++s) {
                        for (int j = 1; j <= i && local[at(s, j)].cost >= 0; ++j) {
                            if (result.comparisons == limit) return result;
                            ++result.comparisons;
                            detail::relax(best[at(k, i)], best[at(k-s, i-j)], local[at(s, j)], ceiling);
                        }
                    }
                }
            }
        }
    }
    const auto& p = best[at(tickets, n)];
    if (p.cost < 0) result.status = Status::insufficient;
    else result = {Status::covered, p.cost, p.count, p.first, result.comparisons};
    return result;
}

struct Period {
    int inflow, demand;
};

struct Requirement {
    Status status = Status::unknown;
    int opening = 0;
};

// Fixed, actually available inflows only. Unused goods can be discarded at
// the cap. Timing is credit, clamp, debit. A later deposit cannot rescue a
// missed prefix, and a valid stock calculation says nothing about funding.
constexpr Requirement minimum_opening(std::span<const Period> path, int cap, int final_floor = 0) noexcept {
    if (cap < 0 || final_floor < 0) return {};
    for (const auto& t : path) if (t.inflow < 0 || t.demand < 0) return {};
    int stock = final_floor;
    for (auto t = path.rbegin(); t != path.rend(); ++t) {
        if (stock > cap - t->demand) return {Status::insufficient};
        stock = std::max(0, stock + t->demand - t->inflow);
    }
    return stock <= cap ? Requirement{Status::covered, stock} : Requirement{Status::insufficient};
}

// The period first credits recurring flow (capped), then charges demand.
// The loss scenario has no purchases. A finite answer counts full payments
// before the first shortfall, including any initial cap loss.
struct Runway {
    bool valid = false, recurring = false;
    int paid = 0, balance = 0, replacement = 0;
};

constexpr Runway runway(int initial, int inflow, int demand, int cap) noexcept {
    if (initial < 0 || initial > cap || inflow < 0 || demand < 0) return {};
    const int available = initial + std::min(cap - initial, inflow);
    if (demand > cap) return {true, false, 0, 0, demand - std::min(demand, inflow)};
    if (inflow >= demand) return {true, true, 0, available - demand, 0};
    const int gap = demand - inflow;
    return available < demand ? Runway{true, false, 0, 0, gap}
                              : Runway{true, false, 1 + (available - demand) / gap, available - demand, gap};
}
} // namespace ew4::algorithms::replenishment
