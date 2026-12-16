#include "recourse.hpp"

#include <iostream>
#include <tuple>

namespace {
using namespace ew4::search;

void check(bool ok) {
    if (!ok) throw std::logic_error("recourse invariant");
}

template<class F>
void reject(F operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::logic_error("accepted invalid support");
}

void examples() {
    constexpr RiskAdjustment risk{.25, 0, 0, 0};
    auto m = std::numeric_limits<int>::max();
    const auto off = std::nullopt;
    const auto locked = recourse({{0, 0, {0, 10}}, {1, 0, {10, 0}}}, risk, 2);
    check(locked.complete && locked.value == 4 && locked.winners.size() == 2);
    const std::vector<RecourseRow> public_signal{{0, 1, {0, 10}}, {1, 0, {10, 0}}};
    auto p = recourse(public_signal, risk, 4);
    check(p.complete && p.value == 10 && p.winners.size() == 1 && p.winners.front()[0] == 1);
    check(!recourse(public_signal, risk, 3).complete);
    check(!recourse(public_signal, risk, 0).value);
    const auto no = recourse({{0, 1, {3, off}}, {1, 1, {off, 10}}}, risk, 0);
    check(no.complete && !no.upper && !no.value);
    const auto overlap = recourse({{0, 0, {0, -1}}, {1, 0, {1, -1}}}, risk, 1);
    check(overlap.value == 0 && overlap.upper == 0 && !overlap.complete);
    const auto ties = recourse({{0, 1, {m, m}}}, {1., -m, m, m}, 2);
    check(ties.winners.size() == 2 && ties.value == m);
    reject([&] { recourse({}, risk, 2); });
    reject([&] { recourse({{0, 1, {2}}, {0, 2, {2}}}, risk, 2); });
    reject([&] { recourse({{0, 1, {2}}, {1, 1, {2, 4}}}, risk, 2); });
    reject([&] { recourse(public_signal, {1.001, 0, 0, 0}, 0); });
}

void enumerated() {
    // Independently enumerate all two-action three-atom tables. Recover
    // the pure prescriptions by rejecting plans that split a signal.
    constexpr int values[3] = {-12, -1, 7};
    constexpr RiskAdjustment risk{.5, 2, 0, 0};
    std::size_t cases = 0;
    for (int enc = 0; enc < 4096; ++enc) {
        for (int bits = 0; bits < 4; ++bits) {
            std::vector<RecourseRow> rows;
            int v = enc;
            for (int i = 0; i < 3; ++i) {
                RecourseRow row{static_cast<unsigned>(i), static_cast<unsigned>((bits >> i) & 1), {}};
                for (int k = 0; k < 2; ++k) {
                    row.payoff.emplace_back();
                    if (v % 4 != 3) row.payoff.back() = values[v % 4];
                    v /= 4;
                }
                rows.push_back(row);
            }
            auto result = recourse(rows, risk, 4);
            std::optional<int> high;
            std::set<int> best, proposed;
            for (int plan = 0; plan < 8; ++plan) {
                bool valid = true;
                int total = 0, worst = 10;
                for (int k = 0; k < 3; ++k) {
                    const int choice = (plan >> k) & 1;
                    if (!rows[k].payoff[choice]) { valid = false; break; }
                    for (int j = 0; j < k; ++j)
                        if (rows[j].signal == rows[k].signal && ((plan >> j) & 1) != choice) valid = false;
                    total += *rows[k].payoff[choice];
                    worst = std::min(worst, *rows[k].payoff[choice]);
                }
                if (!valid) continue;
                const int sum = total / 3 + worst;
                const int score = (sum + (sum >= 0 ? 1 : -1)) / 2 - 2;
                if (!high || score > *high) { best.clear(); high = score; }
                if (score == *high) best.insert(plan);
            }
            for (const auto& solution : result.winners) {
                int plan = 0;
                for (int k = 0; k < 3; ++k) {
                    auto index = std::find(result.signals.begin(), result.signals.end(), rows[k].signal);
                    plan |= static_cast<int>(solution.at(index - result.signals.begin())) << k;
                }
                check(proposed.insert(plan).second);
            }
            check(result.complete && result.value == high && result.upper == high && proposed == best);
            auto partial = recourse(rows, risk, 1);
            check(!high || (*partial.upper >= *high && *partial.value <= *high));
            ++cases;
        }
    }
    std::cout << "native prescriptions " << cases << '\n';
}
} // namespace

int main() try {
    examples();
    enumerated();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
