#include "search/risk.hpp"
#include <iostream>

int main() {
    double weight;
    int fee,credit,n;
    while (std::cin >> weight >> fee >> credit >> n) {
        if (!(0 <= weight && weight <= 1) || n < 1 || n > 96 || credit > 18) return 2;
        std::vector<int> y(n);
        for (auto& x : y) if (!(std::cin >> x)) return 3;
        const auto v = ew4::search::summarize_risk(y,{weight,fee,credit,18});
        std::cout << v.expected_val << ' ' << v.worst_val << ' ' << v.total_score << '\n';
    }
    return std::cin.eof() && std::cout ? 0 : 1;
}
