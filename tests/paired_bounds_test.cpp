#include "paired_bounds.hpp"

#include <climits>
#include <iostream>
#include <stdexcept>

using namespace ew4::search;

namespace {
void check(bool ok) {
    if (!ok) throw std::logic_error("paired bound");
}

bool certified(std::span<const PairedColumn> records, const PairedUpper& r, bool reverse = false) {
    return check_paired_relaxation(records, reverse, r.relaxed, r.thresholds,
                                   r.mean_numerator, r.tail_numerator);
}

void fractional() {
    std::vector<PairedColumn> rows{
        {{0, 10}, {-10, 0}, 10, 10}, {{10, 10}, {-10, -10}, 20, 20},
        {{5, 5}, {5, 5}, 0, 0}, {{5, 5}, {5, 5}, 0, 0}, {{5, 5}, {5, 5}, 0, 0}
    };
    const auto u = bound_paired_difference(rows, 1, 1).value();
    const auto v = bound_paired_difference(rows, 1, 1, true).value();
    check(certified(rows, u) && certified(rows, v, true));
    check(u.tail_numerator == 70 && u.relaxed[0].a == 5 && u.relaxed[0].b == -5);
    check(u.exact() && u.outer == 14 && v.tail_numerator == -55);
    auto bad = u;
    bad.thresholds.pop_back();
    check(!certified(rows, bad));
    bad = u;
    bad.thresholds.front().first++;
    check(!certified(rows, bad));
    bad = u;
    bad.thresholds[1].second = INT_MIN;
    check(!certified(rows, bad));
    bad = u;
    bad.relaxed[0].b++;
    check(!certified(rows, bad));
    bad = u;
    bad.mean_numerator++;
    check(!certified(rows, bad));
    bad = u;
    bad.tail_numerator--;
    check(!certified(rows, bad));
}

void integer() {
    std::vector<PairedColumn> rows(4, {{8, 8}, {4, 4}, 4, 4});
    rows[0] = {{-4, -4}, {-9, -9}, 5, 5};
    const auto x = bound_paired_difference(rows, 1, 2).value();
    check(certified(rows, x) && x.exact());
    // Charging A after rounding reverses the sign relative to the rational comparison.
    const auto same = bound_paired_difference(rows, 12, 24).value();
    check(same.outer == x.outer && same.attained == x.attained && same.thresholds == x.thresholds);
    check(x.mean_numerator + x.tail_numerator - 8 * 5 == -3 && x.outer - 5 == 1);
    rows.assign(4, {{1, 1}, {1, 1}, 0, 0});
    rows[0] = {{-4, -1}, {-1, 2}, -3, -3};
    const auto y = bound_paired_difference(rows, 1, 2).value();
    check(certified(rows, y) && y.relaxed[0].a == -1 && y.witness[0].a == -4);
    check(y.attained == -1 && y.outer >= -1);
    rows.assign(5, {{1, 1}, {4, 4}, -3, -3});
    rows[0] = {{1, 1}, {0, 0}, 1, 1};
    const auto z = bound_paired_difference(rows, 1, 1).value();
    check(certified(rows, z) && z.tail_numerator == 1 && z.outer == 1 && z.exact());
}

void extremes() {
    std::vector<PairedColumn> rows(96, {{INT_MIN, INT_MAX}, {INT_MIN, INT_MAX}, INT64_MIN, INT64_MAX});
    for (const bool reverse : {false, true}) {
        auto r = bound_paired_difference(rows, 999999, 1000000, reverse).value();
        check(certified(rows, r, reverse) && r.outer == 4294967295LL && r.exact());
    }
    for (auto& row : rows) row.delta_low = row.delta_high = 0;
    const auto x = bound_paired_difference(rows, 4, 25).value();
    check(certified(rows, x) && x.exact() && x.outer == 0);
    rows[0].delta_high = 1;
    const auto y = bound_paired_difference(rows, 0, 1).value();
    check(certified(rows, y) && y.outer == 1 && y.exact());
    check(!bound_paired_difference({}, 1, 2));
    check(!bound_paired_difference(rows, 0, 0));
    check(!bound_paired_difference(rows, -1, 10));
    check(!bound_paired_difference(rows, 2, 1));
    check(!bound_paired_difference(rows, 1, 1000001));
    rows[0].delta_low = 2;
    check(!bound_paired_difference(rows, 1, 2));
    rows[0] = {{0, 0}, {2, 4}, 0, 1};
    check(!bound_paired_difference(rows, 1, 2, true));
    check(!certified(rows, y));
}
} // namespace

int main() {
    fractional();
    integer();
    extremes();
    std::cout << "paired column bounds verified\n";
}
