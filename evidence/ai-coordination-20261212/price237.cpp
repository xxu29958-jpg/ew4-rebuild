// Standalone text harness. No game or solver implementation in the verifier.
#include "matching.hpp"

#include <iostream>
#include <stdexcept>

using namespace ew4::algorithms::matching;

int main() try {
    int n = 0, m = 0;
    while (std::cin >> n >> m) {
        if (n < 0 || n > 16 || m < 0 || m > 16) return 2;
        std::vector<Row> all(n+1, Row(m));
        for (auto& row : all) for (auto& e : row) if (!(std::cin >> e)) return 2;
        Work work;
        const Market market(m, std::span<const Row>(all).first(n), work);
        const auto change = market.marginal(all.back(), work);
        const auto witness = market.assign(all.back(), work);
        std::cout << market.value() << ' ' << change.gross << ' ' << change.job
                  << ' ' << work.bids << ' ' << work.displacements << ' ' << work.scans;
        for (auto x : market.removal_losses()) std::cout << ' ' << x;
        for (auto x : market.owners()) std::cout << ' ' << x;
        for (auto x : witness) std::cout << ' ' << x;
        std::cout << '\n';
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
