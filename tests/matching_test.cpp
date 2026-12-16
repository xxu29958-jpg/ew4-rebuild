#include "matching.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4::algorithms::matching;

void check(bool x, std::source_location loc = std::source_location::current()) {
    if (!x) {
        std::cerr << "failed at " << loc.line() << '\n';
        throw std::logic_error("marginal assignment");
    }
}

Value reference(const std::vector<Row>& rows, int jobs, int omit = -1, int i = 0, unsigned mask = 0) {
    if (i == static_cast<int>(rows.size())) return 0;
    Value value = reference(rows, jobs, omit, i+1, mask);
    for (int j = 0; j < jobs; ++j) {
        if (j != omit && !(mask & (1U << j)) && rows[i][j] > 0)
            value = std::max(value, rows[i][j] + reference(rows, jobs, omit, i+1, mask | (1U << j)));
    }
    return value;
}

Value read(const std::vector<Row>& rows, std::span<const int> owners) {
    std::vector<bool> used(rows.size());
    Value value = 0;
    for (std::size_t i = 0; i < owners.size(); ++i) {
        const int id = owners[i];
        if (id < 0) continue;
        check(!used.at(id) && rows[id][i] > 0);
        used[id] = true;
        value += rows[id][i];
    }
    return value;
}

void compare(std::vector<Row> rows, const Row& offer) {
    Work work;
    const auto n = static_cast<int>(offer.size());
    const Market m(n, rows, work);
    check(m.value() == reference(rows,n) && m.value() == read(rows,m.owners()));
    for (int j = 0; j < n; ++j)
        check(m.removal_losses()[j] == m.value() - reference(rows, n, j));
    const auto before = work;
    const auto gain = m.marginal(offer,work);
    check(work.bids == before.bids && work.displacements == before.displacements && work.scans == offer.size());
    check((gain.job < 0) == (gain.gross == 0));
    rows.push_back(offer);
    const auto next = m.assign(offer,work);
    check(m.value() + gain.gross == read(rows,next) && read(rows,next) == reference(rows,n));
}

void exercise() {
    Work work;
    const Row offer{2,0,0,0};
    const std::array<Row,3> chain{{{100,99,0,0}, {0,40,40,0}, {0,0,8,8}}};
    const Market market(4, chain, work);
    check(market.value() == 148 && market.removal_losses()[0] == 1);
    check(market.assign(offer,work) == std::vector<int>({3,0,1,2}));
    const auto legacy = market.assign(Row{1,0,0,0},work);
    check(std::equal(legacy.begin(),legacy.end(),market.owners().begin()));
    // Two offers for a single opening cannot each fill it.
    const Market open(1, {}, work);
    const std::array<Row,1> taken{{{7}}};
    const Market filled(1, taken, work);
    check(open.marginal(taken[0],work).gross == 7 && !filled.marginal(taken[0],work).gross);
    constexpr auto top = std::numeric_limits<std::int32_t>::max();
    compare({{top,top,0},{0,top,top}}, {top,0,0});
    compare({}, {});
    compare({{}, {}}, {});
    compare({}, {1,0,-3});
    compare({{-4,-100}, {-5,-5}}, {-1,-1});
    compare({{3,6,1},{0,8,1}}, {1,0,1});
    bool threw = false;
    try { (void)market.marginal(taken[0],work); }
    catch (const std::invalid_argument&) { threw = true; }
    check(threw);
    threw = false;
    try { Market wrong(0,taken,work); }
    catch (const std::invalid_argument&) { threw = true; }
    check(threw);
}
} // namespace

int main() try {
    exercise();
    constexpr std::array<int, 3> values{0, 1, 3};
    for (int i = 0; i < 19683; ++i) {
        auto code = i;
        std::vector<Row> rows(3, Row(3));
        for (auto& row : rows) for (auto& edge : row) {
            edge = values[code % 3];
            code /= 3;
        }
        compare(rows, {4,0,1});
        compare(rows, {0,1,0});
    }
    std::cout << "assignment value, task removals, displacements and feasibility verified\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
