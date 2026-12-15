// Standalone native adapter for recorded inverse queries. No simulator or RNG.
#include "risk_bounds.hpp"

#include <fstream>
#include <iostream>
#include <string>

using namespace ew4::search;

void require(bool ok) {
    if (!ok) throw std::logic_error("invalid inverse comparison");
}

int main(int argc, char** argv) {
    require(argc == 2);
    std::ifstream stream(argv[1]);
    require(stream.good());
    std::int64_t probes = 0;
    int n;
    while (stream >> n) {
        require(n >= 1 && n <= 96);
        std::vector<int> values(n - 1);
        for (int& v : values) stream >> v;
        ObservationRange bounds{};
        RiskAdjustment cost{};
        int target = 0, tie = 0, observed = 0;
        stream >> bounds.low >> bounds.high >> cost.tail_weight >> cost.transition_cost
               >> cost.information >> cost.information_cap >> target >> tie >> observed;
        const auto w = cost.tail_weight;
        require(!stream.fail() && (tie == 0 || tie == 1));
        // Tested only on the arithmetic described in inverse209.md.
        require(w == 0 || w == 1 || (w >= 1./1024 && w <= 1023./1024));
        const MissingReturn p(values);
        auto ahead = [&](int score) { return score > target || (score == target && tie); };
        int calls = 0;
        auto first = p.first(bounds, [&](RiskPoint r) {
            ++calls;
            return ahead(cost(r.mean, r.tail));
        });
        require(calls > 0 && calls <= 33);
        auto check = [&](int x) {
            ++probes;
            values.push_back(x);
            const auto fresh = summarize_risk(values, cost);
            values.pop_back();
            const auto y = p.components(x);
            require(fresh.expected_val == y.mean && fresh.worst_val == y.tail);
            require(fresh.total_score == cost(y.mean, y.tail));
            if (x >= bounds.low && x <= bounds.high)
                require(ahead(fresh.total_score) == (first && x >= *first));
            return fresh.total_score;
        };
        require(observed >= bounds.low && observed <= bounds.high);
        const auto actual = check(observed);
        check(bounds.low);
        check(bounds.high);
        if (first) {
            check(*first);
            if (*first > bounds.low) check(*first - 1);
        }
        if (std::int64_t{bounds.high} - bounds.low <= 128)
            for (auto x = std::int64_t{bounds.low}; x <= bounds.high; ++x) check(static_cast<int>(x));
        std::cout << (first ? std::to_string(*first) : "none") << ' ' << actual << ' ' << calls << '\n';
    }
    require(stream.eof() && probes > 0);
    std::cerr << probes << " freshly sorted checks\n";
}
