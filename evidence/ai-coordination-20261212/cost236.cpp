// Stream adapter for oracle236.py. No game structures or random draws.
#include "replenishment.hpp"

#include <iostream>
#include <vector>

using namespace ew4::algorithms::replenishment;
int main() {
    int kind;
    while (std::cin >> kind) {
        if (kind == 0) {
            int need, cash, slots, count;
            if (!(std::cin >> need >> cash >> slots >> count) || count < 0) return 2;
            std::vector<std::vector<Lot>> prices(count);
            std::vector<Purse> wallets;
            int key = 0;
            for (auto& list : prices) {
                int avail, offers;
                if (!(std::cin >> avail >> offers) || offers < 0) return 2;
                for (int j = 0; j < offers; ++j) {
                    int q, p;
                    if (!(std::cin >> q >> p)) return 2;
                    list.push_back({q, p, key++});
                }
                wallets.push_back({avail, list});
            }
            auto print = [](Receipt p) {
                std::cout << ' ' << int(p.status) << ' ' << p.cost << ' ' << p.operations << ' '
                          << p.first << ' ' << p.comparisons;
            };
            const auto floor = relaxed_price(need, cash, wallets, slots);
            std::cout << int(floor.status) << ' ' << floor.price_floor << ' ' << floor.listings;
            print(quote(need, cash, wallets));
            print(quote_limited(need, cash, wallets, slots));
            print(quote_limited(need, cash, wallets, slots, 96));
        } else if (kind == 1) {
            int cap, final_floor, n;
            if (!(std::cin >> cap >> final_floor >> n) || n < 0) return 2;
            std::vector<Period> path(n);
            for (auto& day : path)
                if (!(std::cin >> day.inflow >> day.demand)) return 2;
            const auto need = minimum_opening(path, cap, final_floor);
            std::cout << int(need.status) << ' ' << need.opening;
        } else return 2;
        std::cout << '\n';
    }
    return std::cin.eof() && std::cout ? 0 : 2;
}
