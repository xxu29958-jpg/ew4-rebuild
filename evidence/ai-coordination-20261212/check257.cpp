// Re-apply the shipping integer risk rule to each offline comparison.
#include "search/risk.hpp"
#include <iostream>
#include <vector>
int main() {
    ew4::search::RiskAdjustment a{};
    int count=0;
    while (std::cin >> a.tail_weight) {
        int mean=0,tail=0,total=0,n=0;
        if (!(std::cin >> a.transition_cost >> a.information >> a.information_cap >> mean >> tail >> total >> n)
            || n<1 || n>64) return 1;
        std::vector<int> sample(static_cast<std::size_t>(n));
        for (int& value:sample) if (!(std::cin>>value)) return 2;
        const auto s=ew4::search::summarize_risk(sample,a);
        if (s.expected_val!=mean || s.worst_val!=tail || s.total_score!=total) return 3;
        ++count;
    }
    if (!std::cin.eof() || !count) return 4;
    std::cout<<"risk comparisons "<<count<<'\n';
}
