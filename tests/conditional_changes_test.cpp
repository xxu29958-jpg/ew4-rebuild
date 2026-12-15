#include "conditional_changes.hpp"

#include <iostream>
#include <limits>
#include <string>

using namespace ew4::search;
using Table = CompletionTable<3, std::string>;

namespace {
void check(bool ok) {
    if (!ok) throw std::logic_error("wrong support, value, or propagation");
}
template<class F> void reject(F f) {
    try { f(); } catch (const std::invalid_argument&) { return; }
    throw std::logic_error("incompatible table accepted");
}

void tests() {
    const Table a("test", {{4,{0,0,1},10},{2,{1,0,0},9},{7,{1,1,0},9},{3,{2,2,2},-8}});
    const Table b("test", {{4,{0,0,1},0},{2,{1,0,0},9},{7,{1,1,0},9},{8,{3,3,3},9}});
    const auto c = a.compare(b, {}, 0);
    check(c.propagated() == -1 && c.parent.delta() == -1);
    check(c.parent.after.winners == std::vector<int>({2,7,8}));
    check(c.groups.at(0).delta() == -10 && c.groups.at(1).delta() == 0);
    check(!c.groups.at(2).contribution(c.parent.before) && !c.groups.at(3).delta());
    check(c.groups.at(3).contribution(c.parent.before) == -1);
    const Table::Filter h{1, std::nullopt, 0};
    const auto d = a.compare(b, h, 1);
    check(d.parent.after.count == 2 && d.parent.before.winners.size() == 2);
    check(d.parent.delta() == 0 && d.propagated() == 0);
    check(a.best({0,0,1}).value == 10 && b.best({0,0,1}).value == 0);
    check(!a.best({0,1,0}).value && a.best({0,1,0}).winners.empty());
    const auto lost = a.compare(b, {2,2,std::nullopt}, 2);
    check(!lost.propagated() && !lost.parent.delta() && !lost.parent.after.value);
    const Table none("test", {});
    check(!none.compare(a, {}, 1).propagated() && !none.compare(none, {}, 2).propagated());
    const int lo=std::numeric_limits<int>::min(), hi=std::numeric_limits<int>::max();
    const Table extremes("test", {{0,{0,0,0},lo},{1,{1,1,1},hi}});
    const Table reduced("test", {{0,{0,0,0},lo}});
    check(extremes.compare(reduced, {}, 2).propagated() == -4294967295LL);
    check(reduced.compare(extremes, {}, 2).propagated() == 4294967295LL);
    check(restriction_bounds({lo,lo},ScoreInterval{hi,hi}).low == 4294967295LL);
    check(restriction_bounds({-1,5},ScoreInterval{1,2}).high == 3);
    check(restriction_bounds({-1,5},ScoreInterval{1,2}).low == 0);
    check(restriction_bounds({-2,8},std::nullopt).high == 0);
    const Table mix("x", {{0,{0,0},100},{1,{0,1},10},{2,{1,0},10},{3,{1,1},0}});
    const auto effect = mix.interaction({}, {1}, {std::nullopt,1});
    check(effect && effect->conflict == 10 && effect->excluded == 90 && effect->difference() == -80);
    const Table synergy("y", {{0,{0,0},0},{1,{0,1},-1},{2,{1,0},-1},{3,{1,1},1}});
    check(synergy.interaction({}, {1}, {std::nullopt,1})->difference() == 0);
    check(!mix.interaction({}, {1}, {0}) && !mix.interaction({2}, {}, {}));
    const CostInterval pairs[]{{-2,4},{3,6},{2,3},{3,5}};
    const auto bounds = paired_restriction_bounds(2, 2, pairs);
    check(bounds.low == 2 && bounds.high == 4 && paired_restriction_bounds(1, 0, {}).high == 0);
    const CostInterval common[]{{1,1}};
    check(paired_restriction_bounds(1, 1, common).low == 1);
    check(paired_restriction_bounds(1, 1, common).high == 1);
    check(restriction_bounds({-100,100},ScoreInterval{-99,101}).high == 201);
    reject([&] { (void)paired_restriction_bounds(3, 1, pairs); });
    reject([&] { (void)paired_restriction_bounds(1, 3, pairs); });
    reject([] { (void)paired_restriction_bounds(0, 0, {}); });
    reject([] { const CostInterval bad[]{{1,0}}; (void)paired_restriction_bounds(1, 1, bad); });
    reject([&] { (void)a.compare(b,h,2); });
    reject([&] { (void)a.compare(b,{},3); });
    reject([&] { (void)a.compare(Table("other",{}),{},1); });
    reject([] { Table("test",{{0,{},0},{0,{},1}}); });
    reject([] { Table("test",{{-1,{},1}}); });
    reject([] { (void)restriction_bounds({1,0},{}); });
    reject([] { (void)restriction_bounds({0,1},ScoreInterval{2,0}); });
}
}

int main() try {
    tests();
    std::cout << "conditional snapshots, ties and changes OK\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
