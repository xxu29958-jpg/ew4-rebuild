#pragma once

#include "planner.hpp"

#include <array>
#include <string>
#include <vector>

namespace dispatch {

struct Lane {
    int id = -1, value{}, duration{}, region{};
    bool admissible{}, contested{};
    Estimate estimate{};
};

// Reuse one set of forecasts, zone weights and admissible offers for a
// specific market and observer. A different policy gets a different cache.
struct Catalog {
    const Network& map;
    View observation;
    Policy policy;
    std::array<std::array<Lane, batch>, fleet> lanes{};
    std::array<int, 2> pressure{}, allowance{};
    std::array<int, batch> region{};
    std::array<std::vector<int>, fleet> options;
    Catalog(const Network& g, const View& v, Policy p, Cost& cost);
    int merit(const Manifest& loads, bool review) const;
    Manifest assemble(Manifest order, Manifest primary, Manifest fallback) const;
    std::vector<Manifest> reactions() const;
};

// Offline capacity audit. Each cell is a minimum pair of regional loads.
struct RegionalReport {
    int legal = 0;
    unsigned peak = 0;
    std::string cells;
};
RegionalReport audit_regions(const Catalog& book);

std::vector<Offer> generate(const Catalog& book, Cost& cost);
Offer proposal(const Catalog& book, Manifest loads, bool extra);
int balance(const Network& g, const World& s, int perspective, const Policy& policy, Cost& cost,
            const Catalog* departures);

} // namespace dispatch
