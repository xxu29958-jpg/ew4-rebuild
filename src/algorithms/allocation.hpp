#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>

namespace ew4::algorithms {

template<std::size_t N>
using Amounts = std::array<int, N>;

// Candidate-local constraints. One identity can be assigned at most once.
// Keep the accumulation and final capacity check separate so the adapter can
// preserve the order in which it diagnoses infeasible proposals.
template<std::size_t N, class Identity>
class Claims {
    std::array<std::int64_t, N> totals_{};
    std::set<Identity> used_;
  public:
    bool add(Amounts<N> cost) {
        for (int x : cost) if (x < 0) return false;
        for (std::size_t i = 0; i < N; ++i) totals_[i] += cost[i];
        return true;
    }
    bool assign(Identity id) { return used_.insert(id).second; }
    bool fits(Amounts<N> capacity) const {
        for (std::size_t i = 0; i < N; ++i) if (totals_[i] > capacity[i]) return false;
        return true;
    }
};

// Only the part of a request covered by the same account is available
// now. No reservation or transfer. Competing uses must still share a ledger.
template<std::size_t N>
constexpr Amounts<N> covered_request(Amounts<N> request, Amounts<N> available) {
    for (std::size_t i = 0; i < N; ++i)
        request[i] = std::max(0, std::min(request[i], available[i]));
    return request;
}

// Future minimum allocations and existing balances overlap. The state tracks
// both constraints, avoiding a second grant against already earmarked funds.
// Callers supply nonnegative balances and prices. No application state is held.
template<std::size_t N>
class MinimumRequests {
    std::array<std::int64_t, N> free_{}, room_{};
  public:
    explicit MinimumRequests(Amounts<N> capacity) {
        for (std::size_t i = 0; i < N; ++i) room_[i] = free_[i] = capacity[i];
    }
    void account_balance(Amounts<N> balance) {
        for (std::size_t i = 0; i < N; ++i) free_[i] -= balance[i];
    }
    void inherit(Amounts<N> floor, Amounts<N> balance) {
        for (std::size_t i = 0; i < N; ++i) {
            room_[i] -= floor[i];
            free_[i] -= std::max(0, floor[i] - balance[i]);
        }
    }
    bool request(Amounts<N>& floor, Amounts<N> balance, Amounts<N> price) {
        Amounts<N> extra{}, raise{};
        for (std::size_t i = 0; i < N; ++i) {
            raise[i] = balance[i] < price[i] ? std::max(0, price[i] - floor[i]) : 0;
            extra[i] = std::max(0, price[i] - std::max(balance[i], floor[i]));
            if (raise[i] > room_[i] || extra[i] > std::max<std::int64_t>(0, free_[i])) return false;
        }
        for (std::size_t i = 0; i < N; ++i) {
            floor[i] += raise[i];
            room_[i] -= raise[i];
            free_[i] -= extra[i];
        }
        return true;
    }
};

inline int capped_request(int& remaining, int local, int wish, int divisor) {
    const int amount = std::max(0, std::min({remaining, local + remaining / divisor, wish}));
    remaining -= amount;
    return amount;
}

inline int proportional_credit(int income, int weight, int total, int numerator, int denominator) {
    if (income <= 0 || total <= 0) return 0;
    return static_cast<int>(std::int64_t{numerator} * income * weight / (std::int64_t{denominator} * total));
}

inline void fund_shortfall(int& available, int& local, int floor) {
    const int transfer = std::min(std::max(0, available), std::max(0, floor - local));
    local += transfer;
    available -= transfer;
}

// Initial pool fixes the denominator for every grant. Integer remainders
// remain unassigned. Weights must be nonnegative and stable during payout.
template<std::size_t N, class Range, class Weight, class Grant>
void apportion(Amounts<N>& remaining, const Range& entries, Weight weight, Grant grant) {
    std::int64_t total = 0;
    for (const auto& entry : entries) total += weight(entry);
    if (total <= 0) return;
    const auto pool = remaining;
    for (const auto& entry : entries) {
        const auto w = weight(entry);
        Amounts<N> share{};
        for (std::size_t i = 0; i < N; ++i) {
            share[i] = std::min(remaining[i], static_cast<int>(std::int64_t{pool[i]} * w / total));
            remaining[i] -= share[i];
        }
        grant(entry, share);
    }
}

// A relocation updates several nonnegative counts by the same amount (for
// example, available stock, its reference level, and the depot total). Bound
// both sides together. Clipping individual entries later would change deltas.
template<std::size_t N>
constexpr int transfer_limit(int request, const Amounts<N>& source, const Amounts<N>& destination) noexcept {
    static_assert(N > 0);
    int amount = std::max(0, request);
    for (std::size_t i = 0; i < N; ++i) {
        if (source[i] <= 0 || destination[i] < 0) return 0;
        amount = std::min({amount, source[i], std::numeric_limits<int>::max() - destination[i]});
    }
    return amount;
}

// Capacity that arrives later contributes less to forecasts. This is never
// authority to execute a transfer or to mark it as delivered.
struct ArrivalValue {
    int unreachable;
    int missing_percent;
    int floor_percent;
    int decay_per_period;
    int first_percent = 100;

    int operator()(int amount, int eta) const noexcept {
        const int percent = eta >= unreachable ? missing_percent
            : std::max(floor_percent, first_percent - decay_per_period * (eta - 1));
        return static_cast<int>((static_cast<std::int64_t>(amount) * percent) / 100);
    }
};

enum class Progress { unavailable, committed, in_transit, arrived };

inline Progress measure_progress(int current, int destination, int origin, bool has_origin) {
    if (current < 0) return Progress::unavailable;
    if (current == destination) return Progress::arrived;
    return has_origin && current != origin ? Progress::in_transit : Progress::committed;
}

// Discrete expansion policy. Call only after application-specific feasibility
// gates. Preserve a single draw even if the resulting score cannot pass.
struct StockPolicy {
    int band;
    int certain;
    int base_chance;
    int chance_step;

    int score(int balance, int stock, int upkeep) const {
        const int base = balance >= band ? 2 : balance >= 0 ? 1 : balance >= -band ? -1 : -2;
        int reserve = stock;
        if (reserve < upkeep) reserve = 0;
        else if (upkeep > 0) reserve /= upkeep;
        if (balance <= band) reserve /= balance > 0 ? 2 : balance > -band ? 3 : 4;
        return base + reserve;
    }
    bool admit(int value, int roll) const {
        return value >= 0 && (value >= certain || roll <= base_chance + value * chance_step);
    }
};

} // namespace ew4::algorithms
