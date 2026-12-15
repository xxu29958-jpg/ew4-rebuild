#include "shared_returns.hpp"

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

// Independent of rule data. A shared outcome can have different contractual
// preferences, and a rounded tie still has to respect the caller's order.
void shared() {
    const auto fixed = [](int x) { return ObservationRange{x,x}; };
    const auto value = [](std::size_t j, RiskPoint p) { return j == 0 ? p.tail : p.mean; };
    const std::array boxes{ObservationRange{0,4}, ObservationRange{2,6}};
    std::array sets{SharedReturns(boxes, 128), SharedReturns(boxes, 128)};
    const std::array<std::size_t,3> labels{0,0,1};
    const std::array<std::size_t,1> a{0}, b{1}, c{2};
    auto tie = conditional_gap(sets, labels, a, b, value)->difference;
    // Looking at corners alone would have certified the later entry.
    check(tie.exact() && tie.attained == 0 && tie.witness.tail == tie.witness.mean);
    auto equal = sets[0].realize(tie.witness);
    check(equal && equal->size() == 2 && std::min(equal->at(0),equal->at(1)) == tie.witness.tail);
    check(conditional_gap(sets, labels, a, c, value)->difference.attained == 3);
    check(!conditional_gap(sets, labels, {}, c, value));
    const std::array<std::size_t,2> both{0,1};
    check(conditional_gap(sets, labels, both, both, value)->difference.attained == 0);

    // Extremal difference at an interior mean, even away from clipping.
    const std::array interior{fixed(0), ObservationRange{0,10}};
    const auto fee = [](int cost) {
        return [cost](RiskPoint p) { return RiskAdjustment{1.0 / cost,0,0,0}(p.mean,p.tail); };
    };
    SharedReturns exact(interior,64), small(interior,3);
    const auto r = exact.gap(fee(3),fee(2)), loose = small.gap(fee(3),fee(2));
    check(exact.complete() && r.exact() && r.attained == 1 && r.witness.mean == 4);
    check(!small.complete() && !loose.exact() && loose.attained == 0 && loose.upper >= r.attained);
    check(!exact.realize({4,1}) && !small.realize({4,0}));

    const std::array zero{fixed(-1), fixed(3)};
    const auto cross = SharedReturns(zero,0).gap(
        [](RiskPoint p) { return RiskAdjustment{.25,0,0,0}(p.mean,p.tail); },
        [](RiskPoint p) { return RiskAdjustment{.75,0,0,0}(p.mean,p.tail); });
    check(cross.exact() && cross.attained == 2);

    // A ceiling on one cell can force all four others to carry the tail.
    const auto ten = ObservationRange{0,10};
    const std::array bottleneck{fixed(0),ten,ten,ten,ten};
    SharedReturns load(bottleneck, 256);
    check(load.complete() && !load.realize({1,1}) && !load.realize({3,1}));
    const auto fill = load.realize({4,1});
    check(fill && fill->front() == 0 && *std::min_element(fill->begin()+1,fill->end()) >= 5);

    // Both endpoints of the tail at mean zero are ties. An interior
    // negative tail breaks the tie under signed half-away rounding.
    const std::array signed_box{ObservationRange{-2,2},ObservationRange{-2,2}};
    SharedReturns signs(signed_box, 256);
    check(signs.gap(fee(3),fee(2)).attained == 1);
    check(signs.realize({0,-1}).has_value());
    std::array<ObservationRange,64> large;
    large.fill(ten);
    SharedReturns relaxed(large, 256);
    check(!relaxed.complete() && !relaxed.realize({3,2}));
    check(relaxed.realize({10,10}).value().size() == 64);

    const int low = std::numeric_limits<int>::min(), high = std::numeric_limits<int>::max();
    const std::array wide{ObservationRange{low,high}};
    const auto id = [](RiskPoint p) { return p.mean; };
    SharedReturns partial(wide, 8192);
    auto fallback = partial.gap(id,id);
    check(fallback.attained == 0 && fallback.upper == 4294967295LL && !partial.complete());
    bool rejected = false;
    try {
        sets[1] = partial;
        (void)conditional_gap(sets, labels, a, c, value);
    } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected);
}

void inverse() {
    constexpr auto lo = std::numeric_limits<int>::lowest();
    constexpr auto hi = std::numeric_limits<int>::max();
    const MissingReturn one({});
    const auto all = one.first({lo, hi}, [](RiskPoint p) { return p.tail >= lo; });
    check(all && *all == lo);
    check(one.first({lo, hi}, [](RiskPoint p) { return p.mean == hi; }) == hi);
    check(!one.first({lo, hi}, [](RiskPoint) { return false; }));
    bool rejected = false;
    try {
        (void)one.first({hi, lo}, [](RiskPoint) { return true; });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);

    std::vector<int> known;
    for (int n = 1; n <= 96; ++n) {
        const MissingReturn pending(known);
        const RiskAdjustment cost{.25, n % 9, n % 11, 5};
        const auto eval = [&](int x) {
            auto complete = known;
            complete.push_back(x);
            const auto expected = summarize_risk(complete, cost);
            const auto p = pending.components(x);
            check(p.mean == expected.expected_val && p.tail == expected.worst_val);
            return expected.total_score;
        };
        (void)eval(lo);
        (void)eval(hi);
        const auto target = eval(0);
        for (bool tie : {false, true}) {
            auto ahead = [&](int score) { return score > target || (tie && score == target); };
            std::optional<int> expected;
            for (int x = -20; x <= 20; ++x) {
                if (ahead(eval(x)) && !expected) expected = x;
            }
            const auto actual = pending.first({-20, 20}, [&](RiskPoint p) { return ahead(cost(p.mean, p.tail)); });
            check(actual == expected);
        }
        known.push_back(n % 8 == 0 ? hi : n % 6 == 0 ? lo : (5 * n) % 19 - 10);
    }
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
    shared();
    closed();
    inverse();
    std::cout << "Risk bounds on fixed panels OK\n";
}
