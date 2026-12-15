#include "risk_bounds.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
using namespace ew4::search;

namespace {
void check(bool ok) {
    if (!ok) throw std::logic_error("risk support bound");
}

void endpoints() {
    bool rejected = false;
    try {
        (void)bound_risk({});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);
    std::vector<ObservationRange> boxes{{0, 10}, {0, 10}};
    auto fixed = bound_risk(boxes, {10, 10, {}});
    check(fixed && fixed->lower.tail == 0 && fixed->upper.tail == 5);
    check(fixed->lower.mean == 5 && fixed->upper.mean == 5 && fixed->lower_certified_exact);
    check(!bound_risk(boxes, {21, 30, {}}));
    check(!bound_risk(boxes, {5, 4, {}}));
    check(!bound_risk(boxes, {10, 10, 4}));
    check(!bound_risk(boxes, {10, 10, std::numeric_limits<std::int64_t>::max()}));
    boxes[0] = {1, 0};
    check(!bound_risk(boxes));

    boxes = {{-3, 2}, {-2, 3}};
    auto crossing = bound_risk(boxes, {-5, 5, 0});
    check(crossing && crossing->lower.mean == 0 && crossing->upper.mean == 0);
    check(crossing->lower.tail == -3 && crossing->upper.tail == 0);
    auto negative = bound_risk(boxes, {-5, 5, -1});
    check(negative && negative->lower.tail == -3 && negative->upper.tail == -1);

    // A single ordering by lower endpoint, width or center need not find the minimum.
    boxes = {{-20, 24}, {-10, 10}, {-10, 10}, {-2, 0}, {-2, 0}, {100, 100}, {100, 100}, {100, 100}};
    auto greedy = bound_risk(boxes, {304, 304, {}});
    check(greedy && greedy->lower.tail == -10);
    // The price bound may have a gap on a larger panel.
    boxes = {{-2, 2}, {-2, 2}, {-2, 2}, {-10, 10}, {40, 40}, {40, 40}, {40, 40}, {40, 40}};
    auto gap = bound_risk(boxes, {160, 160, {}});
    check(gap && gap->lower.tail == -2);
    check(risk_bounds_detail::relaxed_lower_tail(boxes, 16) == -4);

    const int lo = std::numeric_limits<int>::lowest(), hi = std::numeric_limits<int>::max();
    boxes.assign(20, {200, 200});
    boxes.back() = {lo, hi};
    const auto one_missing = bound_risk(boxes, {3800, 3819, 190});
    check(one_missing && one_missing->lower_certified_exact);
    check(one_missing->lower.tail == 160 && one_missing->upper.tail == 163);
    // Three full weights, followed by a fractional weight. The residual can
    // be assigned to a known observation, even with four unknowns.
    boxes.assign(15, {-3, -3});
    for (std::size_t i = 0; i < 4; ++i) boxes[i] = {-9, 15};
    auto mixed = bound_risk(boxes, {-27, -27, {}});
    check(mixed && mixed->lower_certified_exact && mixed->lower.tail == -6 && mixed->upper.tail == -3);
    boxes.assign(96, {lo, hi});
    auto horizon = bound_risk(boxes, {-48, -48, 0});
    check(horizon && horizon->lower.tail == lo && horizon->upper.tail == -1);
    auto largest = bound_risk(boxes, {96LL * hi, 96LL * hi, hi});
    check(largest && largest->lower.tail == hi && largest->upper.tail == hi);
    check(!bound_risk(boxes, {96LL * lo, 96LL * hi, std::numeric_limits<std::int64_t>::lowest()}));
}

void closed() {
    for (int n = 1; n <= 96; ++n) {
        std::vector<int> returns;
        std::vector<ObservationRange> data;
        for (int i = 0; i < n; ++i) {
            const int x = (7 * i + 3 * n) % 33 - 16;
            returns.push_back(x);
            data.push_back({x, x});
        }
        const auto endpoints = bound_risk(data);
        check(endpoints && endpoints->lower_certified_exact);
        for (double weight : {0., .15, .25, .4, .5, .75, 1.}) {
            const RiskAdjustment fee{weight, 5, 20, 18};
            const auto complete = summarize_risk(returns, fee);
            for (auto p : {endpoints->upper, endpoints->lower}) {
                check(p.mean == complete.expected_val && p.tail == complete.worst_val);
                check(fee(p.mean, p.tail) == complete.total_score);
            }
        }
    }
}
} // namespace

int main() {
    endpoints();
    closed();
    std::cout << "Risk bounds on fixed panels OK\n";
}
