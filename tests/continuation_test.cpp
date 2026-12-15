// Ordered preparation -> routing -> delivery. No game headers.
#include "continuation.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <numeric>
#include <stdexcept>

namespace {
using namespace ew4::search;
void check(bool ok) {
    if (!ok) throw std::logic_error("conditional value mismatch");
}
struct Option {
    std::array<int, 3> order;
    int total_score;
};
struct Menu {
    Adjudication adjudicated;
    std::array<Option, 6> candidates;
    int chosen_candidate_id;
};
int prefix(const Option& a, const Option& b) {
    int n = 0;
    while (n < 3 && a.order[n] == b.order[n]) ++n;
    return n;
}
void fixed() {
    Menu m{{Comparison::shared, {0,1,2,3,4}},
           {{{{0,1,0}, 9}, {{1,2,1}, 4}, {{1,3,1}, 9},
             {{1,2,0}, -1}, {{1,2,2}, 0}, {{0,4,3}, 500}}}, 2};
    auto d = condition<3>(m, 3, prefix);
    check(d.reference == 3);
    check(d.levels[0] == Completion{9,2,5,2});
    check(d.levels[1] == Completion{9,2,4,1});
    check(d.levels[2] == Completion{4,1,3,1});
    check(d.levels[3] == Completion{-1,3,1,1});
    check(d.cost(1) == 0 && d.cost(2) == 5 && d.cost(3) == 5);
    check(condition<3>(m, 4, prefix).cost(3) == 4);
    auto cut = condition<3>(m, 5, prefix);
    check(cut.cost(1) == 0 && !cut.cost(2) && !cut.cost(3) && !cut.levels[2].value);
    check(cut.levels[1].value == 9 && cut.levels[3].witness == -1);
    m.adjudicated.basis = Comparison::individual;
    check(condition<3>(m, 3, prefix) == ConditionalPath<3>{});
    m.adjudicated = {};
    check(!condition<3>(m, 3, prefix).levels[0].value);
    for (int i : {0, 4}) {
        try {
            (void)d.cost(i);
            check(false);
        } catch (const std::out_of_range&) {}
    }
}
void properties() {
    std::array<int, 7> ids{};
    std::iota(ids.begin(), ids.end(), 0);
    constexpr std::array scores{INT_MIN, INT_MIN, 7, 7, INT_MAX, INT_MAX, 0};
    auto length = [](int i) { return 3 - i / 2; };
    do {
        int n = 0, m = 0;
        auto d = maximize_completions<3>(ids, 0, [&](int i) { ++n; return length(i); },
            [&](int i) { ++m; return scores[i]; }, [](int, int) { return false; });
        check(n == 7 && m == 7);
        for (int k = 0; k <= 3; ++k) {
            std::vector<int> eligible;
            for (int i : ids) if (length(i) >= k) eligible.push_back(i);
            auto best = *std::max_element(eligible.begin(), eligible.end(),
                [&](int i, int j) { return scores[i] < scores[j]; });
            const auto& z = d.levels[k];
            check(z.support == static_cast<int>(eligible.size()) && z.ties == 2);
            check(z.witness == best && z.value == scores[best]);
        }
        check(*d.cost(1) + *d.cost(2) + *d.cost(3) == std::int64_t{INT_MAX} - INT_MIN);
    } while (std::next_permutation(ids.begin(), ids.end()));
    for (int invalid : {-1,4}) {
        try {
            (void)maximize_completions<3>(ids, 0, [=](int) { return invalid; },
                [](int) { return 0; }, [](int, int) { return false; });
            check(false);
        } catch (const std::invalid_argument&) {}
    }
}
}
int main() {
    fixed();
    properties();
}
