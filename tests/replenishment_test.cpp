#include "replenishment.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4::algorithms::replenishment;

void require(bool v) {
    if (!v) throw std::logic_error("integer replenishment");
}

void integer_prices() {
    // The best ratio is too expensive. The two small purchases must
    // take place in different accounts despite identical physical units.
    constexpr Lot p[]{ {5, 3, 0}, {20, 9, 1} };
    constexpr Lot q[]{ {5, 4, 2}, {20, 13, 3} };
    Purse accounts[]{ {5, p}, {5, q} };
    auto bill = quote(6, 7, accounts);
    require(bill.status == Status::covered && bill.cost == 7 && bill.operations == 2 && bill.first == 0);
    require(quote(6, 6, accounts).status == Status::insufficient);
    accounts[1].cash -= 2;
    require(quote(6, 8, accounts).status == Status::insufficient);
    accounts[0].cash = 9;
    require(quote(16, 9, accounts).cost == 9);
    require(quote(16, 9, accounts).operations == 1);
    require(quote(16, 9, accounts, 1).status == Status::unknown);
    require(quote(16, 9, accounts, 300, 1).status == Status::unknown);
    require(quote(0, 0, {}).status == Status::covered);
    require(quote(1, 10, {}).status == Status::insufficient);
    constexpr Lot free[]{ {1, 0, 0} };
    const Purse gift[]{ {0, free} };
    require(quote(70, 0, gift).operations == 70);
    constexpr int top = std::numeric_limits<int>::max();
    constexpr Lot all[]{ {top, top, 0} };
    const Purse full[]{ {top, all} };
    require(quote(top, top, full).cost == top);
    constexpr Lot bad[]{ {0, 1, 0} };
    const Purse invalid[]{ {10, bad} };
    require(quote(2, 10, invalid).status == Status::unknown);
    // One owner listing the same quote twice cannot spend twice.
    const Lot copies[]{p[0], p[0]};
    const Purse same[]{ {5, copies} };
    require(quote(10, 10, same).status == Status::insufficient);
}

void timing_and_limits() {
    const Lot a[]{{2, 2, 0}, {5, 7, 1}}, b[]{{3, 3, 2}};
    const Purse accounts[]{{7, a}, {3, b}};
    require(relaxed_price(5, 7, accounts, 2).price_floor == 5);
    require(relaxed_price(5, 6, accounts, 1).status == Status::insufficient);
    require(relaxed_price(5, 6, accounts, 2).status == Status::unknown);
    const auto best = quote_limited(5, 7, accounts, 2);
    require(best.status == Status::covered && best.cost == 5 && best.operations == 2);
    const auto one = quote_limited(5, 7, accounts, 1);
    require(one.status == Status::covered && one.cost == 7 && one.first == 1 && one.operations == 1);
    require(quote_limited(5, 6, accounts, 1).status == Status::insufficient);
    require(quote_limited(5, 7, accounts, 0).status == Status::insufficient);
    require(quote_limited(5, 7, accounts, 2, 1).status == Status::unknown);
    require(quote_limited(5, 7, accounts, 2, 200, 10).status == Status::unknown);
    require(quote_limited(5, 7, accounts, -1).status == Status::unknown);
    // Integer price beats a continuous lower bound of five. Surplus
    // can be discarded, so three small lots are cheaper than 2+3.
    const Lot indivisible[]{{2, 2, 0}, {3, 8, 1}};
    const Purse single[]{{10, indivisible}};
    require(quote(5, 10, single).cost == 6 && quote_limited(5, 10, single, 2).cost == 10);
    const Period waste[]{{3, 1}}, late[]{{0, 1}, {5, 1}}, tight[]{{5, 3}, {0, 3}};
    require(minimum_opening(waste, 1).status == Status::covered && !minimum_opening(waste, 1).opening);
    require(minimum_opening(late, 5).opening == 1 && minimum_opening(late, 5, 5).status == Status::insufficient);
    require(minimum_opening(tight, 5).status == Status::insufficient);
    require(minimum_opening(tight, 6).opening == 1);
    const Period invalid[]{{-1, 0}};
    require(minimum_opening(invalid, 0).status == Status::unknown);
}

void inventory() {
    for (int cap=0; cap<=32; ++cap)
        for (int stock=0; stock<=cap; ++stock)
            for (int gain=0; gain<=36; ++gain)
                for (int spend=0; spend<=36; ++spend) {
                    const auto check = runway(stock, gain, spend, cap);
                    int left = stock, paid = 0;
                    while (paid <= cap + 1 && std::min(cap, left + gain) >= spend) {
                        left = std::min(cap, left + gain) - spend;
                        ++paid;
                        if (paid == 1) require(left == check.balance);
                    }
                    require(check.valid && check.recurring == (paid > cap + 1));
                    if (!check.recurring) require(paid == check.paid);
                }
    require(!runway(7, 2, 5, 6).valid);
    require(runway(10, 4, 6, 10).paid == 3);
}
} // namespace

int main() {
    integer_prices();
    timing_and_limits();
    inventory();
    std::cout << "OK: discrete purchases, local and shared constraints, capped inventories\n";
}
