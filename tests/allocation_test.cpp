#include "allocation.hpp"
#include "assignment.hpp"

#include <iostream>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4;
using namespace algorithms;
void require(bool ok) {
    if (!ok) throw std::logic_error("resource and assignment contract");
}

void requests() {
    static_assert(covered_request<2>({120, 40}, {59, 3}) == Amounts<2>{59, 3});
    require(covered_request<3>({4, 9, 8}, {7, 0, 6}) == Amounts<3>{4, 0, 6});
    require(covered_request<2>({1, -1}, {-1, 3}) == Amounts<2>{0, 0});
    Claims<4, std::string> claims;
    require(claims.assign("A") && !claims.assign("A"));
    require(!claims.add({1, 2, 3, -1}));
    const int high = std::numeric_limits<int>::max();
    require(claims.add({1, 2, high, 4}) && claims.fits({1, 2, high, 4}));
    require(claims.add({0, 0, 1, 0}) && !claims.fits({1, 2, high, 4}));

    MinimumRequests<2> budget({20, 10});
    budget.account_balance({7, 2});
    budget.account_balance({4, 3});
    budget.inherit({9, 2}, {7, 2});
    budget.inherit({1, 1}, {4, 3});
    Amounts<2> inherited{9, 2}, empty{};
    require(!budget.request(inherited, {7, 2}, {12, 8}) && inherited == Amounts<2>{9, 2});
    require(budget.request(inherited, {7, 2}, {12, 7}) && inherited == Amounts<2>{12, 7});
    require(budget.request(inherited, {7, 2}, {12, 7}));
    require(!budget.request(empty, {}, {5, 0}));
    require(budget.request(empty, {}, {4, 0}));
    require(!budget.request(empty, {}, {4, 1}));

    const auto always = [](int x) { return x; };
    for (int cash = 0; cash < 128; ++cash) {
        for (int w = 1; w <= 9; ++w) {
            Amounts<1> unassigned{cash};
            int awarded = 0;
            apportion(unassigned, std::array{w, 1, 2}, always, [&](int weight, auto transfer) {
                require(transfer[0] == cash * weight / (w + 3));
                awarded += transfer[0];
            });
            require(awarded + unassigned[0] == cash);
            require(proportional_credit(cash, w, w + 3, 3, 4) == 3 * cash * w / (4 * (w + 3)));
            int remaining = cash;
            const int piece = capped_request(remaining, w, 36, 3);
            require(piece == std::min({cash, w + cash / 3, 36}) && remaining + piece == cash);
        }
    }
    int free = 3, reserved = 8;
    fund_shortfall(free, reserved, 12);
    require(free == 0 && reserved == 11);
}

void stock_relocation() {
    // A shop can reassign counted crates between two depots. Both the count
    // and the reference for stocktaking move, preserving existing shrinkage.
    constexpr int high = std::numeric_limits<int>::max();
    constexpr Amounts<3> shipment{21, 19, 84};
    static_assert(transfer_limit<3>(35, shipment, {8, 9, 15}) == 19);
    static_assert(transfer_limit<3>(35, shipment, {8, 9, high - 2}) == 2);
    static_assert(transfer_limit<3>(35, shipment, {8, -1, 15}) == 0);
    int checked = 0;
    for (int count = 0; count <= 8; ++count) {
        for (int reference = 0; reference <= 8; ++reference) {
            for (int room = 0; room <= 8; ++room) {
                for (int reference_room = 0; reference_room <= 8; ++reference_room) {
                    for (int request = -1; request <= 10; ++request) {
                        const Amounts<2> a{count, reference}, b{high - room, high - reference_room};
                        const int moved = transfer_limit(request, a, b);
                        int possible = 0;
                        for (int n = 1; n <= request; ++n) {
                            if (n <= count && n <= reference && std::int64_t{b[0]} + n <= high &&
                                std::int64_t{b[1]} + n <= high) possible = n;
                        }
                        require(moved == possible);
                        require((reference - moved) - (count - moved) == reference - count);
                        require((b[1] + moved) - (b[0] + moved) == b[1] - b[0]);
                        ++checked;
                    }
                }
            }
        }
    }
    std::cout << checked << " matched stock transfers\n";
}

void capacity() {
    constexpr StockPolicy policy{40, 4, 30, 20};
    int count = 0;
    for (int balance = -82; balance <= 82; ++balance) {
        for (int take : {0, 1, 6, 11}) for (int stock : {0, 1, 6, 9, 11, 23, 81}) {
            const int base = balance > 39 ? 2 : balance >= 0 ? 1 : balance >= -40 ? -1 : -2;
            int reserve = stock;
            if (reserve < take) reserve = 0;
            else if (take > 0) reserve /= take;
            if (balance <= 40) reserve /= balance > 0 ? 2 : balance >= -39 ? 3 : 4;
            const int score = base + reserve;
            require(policy.score(balance, stock, take) == score);
            for (int roll = 0; roll < 100; ++roll) {
                require(policy.admit(score, roll) == !(score < 0 || (score < 4 && roll > 30 + score * 20)));
                ++count;
            }
        }
    }
    std::cout << count << " threshold comparisons\n";
    constexpr ArrivalValue value{99, 40, 55, 14};
    require(value(100, 1) == 100 && value(100, 4) == 58 && value(100, 5) == 55 && value(100, 99) == 40);
    require(measure_progress(-1, 2, 1, true) == Progress::unavailable);
    require(measure_progress(1, 2, 1, true) == Progress::committed);
    require(measure_progress(3, 2, -1, false) == Progress::committed);
    require(measure_progress(3, 2, 1, true) == Progress::in_transit);
    require(measure_progress(2, 2, 2, true) == Progress::arrived);
}

struct Pickup {
    struct Extra { int id; };
    std::vector<int> chosen, visits;
    std::vector<Extra> later;
    bool recover = false;
    bool eligible(int n) const { return n != 0; }
    int priority(int n) const { return n >= 9 ? 1 : 2; }
    int tie_key(int n) const { return n; }
    int arrival(int n) {
        visits.push_back(n);
        return n == 3 ? 2 : n >= 5 ? 1 : 10;
    }
    bool allow_recovery() const { return recover; }
    bool excluded(int n) const { return n == 1 || n == 2; }
    bool recheck(int n) const { return n != 5; }
    void select(int n) { chosen.push_back(n); }
    void defer(int n) { later.push_back({n}); }
};

void admission() {
    struct Bid { int id; bool feasible; int key; int origin; };
    std::vector<Bid> bids;
    std::map<int, std::size_t> slots;
    int made = 0;
    auto offer = [&](int key, bool allowed) {
        return search::insert_on_demand(bids, slots, key, [&] { return Bid{-1, allowed, key, ++made}; });
    };
    require(offer(7, false) && offer(1, true));
    require(!offer(1, false) && !offer(1, true) && made == 2);
    require(!offer(7, false) && made == 3);
    require(offer(7, true) && bids[0].id == 0 && bids[0].origin == 4);
    require(!offer(7, true) && made == 4 && bids[1].id == 1 && bids[1].origin == 2);
    try {
        search::insert_on_demand(bids, slots, 5, []() -> Bid { throw std::runtime_error("failed build"); });
        require(false);
    } catch (const std::runtime_error&) {
        require(!slots.contains(5) && offer(5, true) && bids.back().id == 2);
    }

    using search::AdmissionLimit;
    require(AdmissionLimit::ordinary(-2, true).full(0, 0));
    for (bool reclaim : {false, true}) {
        for (int cap = 0; cap < 20; ++cap) {
            auto ordinary = AdmissionLimit::ordinary(cap, reclaim);
            for (int rows = 0; rows <= 2 * cap; ++rows) {
                for (int legal = 0; legal <= rows; ++legal) {
                    const bool exhausted = reclaim ? legal >= cap || rows - legal >= cap : rows >= cap;
                    require(ordinary.full(rows, legal) == exhausted);
                }
            }
        }
        for (int n = 0; n <= 2048; ++n) {
            int extra = 0;
            while (4 * (extra + 1) * (extra + 1) <= n) ++extra;
            // Vary the prefix by one usable offer. Widening has the same remaining capacity.
            for (int prefix : {0, 1}) {
                auto window = AdmissionLimit::widening(n, 12 + prefix, 7 + prefix, reclaim);
                for (int added = 0; added <= 2 * extra; ++added) {
                    for (int usable = 0; usable <= added + 5; ++usable) {
                        const bool exhausted = reclaim ? usable >= extra || added >= 2 * extra : added >= extra;
                        require(window.full(12 + prefix + added, 7 + prefix + usable) == exhausted);
                    }
                }
            }
        }
    }
}

void selection() {
    constexpr search::ProbeLimits policy{2, 2, 1, 2, 10};
    std::vector<int> pool{2, 3, 8, 5, 4, 6, 7, 0, 1};
    Pickup a;
    auto first = search::assign_reachable(pool, 2, policy, a);
    require(a.visits == std::vector<int>{1, 2, 3, 4} && first.selected == 1 && first.additional == 0);
    Pickup b;
    b.recover = true;
    auto second = search::assign_reachable(pool, 2, policy, b);
    require(a.chosen == b.chosen && second.deferred == 1 && b.later[0].id == 6);
    require(second.considered == 4 && second.skipped_by_bound == 2 && second.additional == 2);
    require(b.visits == std::vector<int>{1, 2, 3, 4, 6});
    std::set<int> booked{3};
    auto accept = [&](int id) { b.chosen.push_back(id); };
    search::claim_matching(b.later, booked, 2, [](auto) { return false; }, accept);
    require(b.chosen == a.chosen);
    search::claim_matching(b.later, booked, 2, [](auto) { return true; }, accept);
    require(b.chosen == std::vector<int>{3, 6});

    struct Plan { int id; bool feasible; int key; };
    std::vector<Plan> plans;
    std::map<int, std::size_t> slots;
    auto propose = [&](Plan p) {
        return search::insert_unique(plans, slots, std::move(p), [](const Plan& v) { return v.key; });
    };
    require(propose({5, false, 1}) && propose({5, true, 4}) && propose({5, true, 1}));
    require(!propose({5, false, 4}) && plans.size() == 2 && plans[0].id == 0 && plans[0].feasible);
}
} // namespace

int main() {
    requests();
    stock_relocation();
    capacity();
    selection();
    admission();
}
