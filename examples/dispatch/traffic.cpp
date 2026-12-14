#include "rules.hpp"

#include "mixture.hpp"

#include <array>
#include <cmath>
#include <stdexcept>

namespace dispatch {
namespace {
struct Stop {
    int index{};
    double signal{};
    std::array<double, stops> shares{}, hidden{};
    double marginal{};
};
} // namespace

// Offline smoothing. A column is yesterday's stop, a row is today's.
// The rule-level observation filter is forward-only. This second path
// reconstructs its marginals while also estimating where the jam came from.
TrafficEstimate trace_traffic(const Network& g, const Survey& seen, int bulletin, const Belief* previous) {
    namespace mix = math::mixture;
    if ((bulletin != 0 && bulletin != 1) || seen.inspected >= (1u << stops) ||
        seen.sighted < -1 || seen.sighted >= stops || (seen.sighted >= 0 && !seen.contains(seen.sighted)))
        throw std::invalid_argument("invalid traffic survey");
    if (previous) {
        int total = 0;
        for (int p : previous->weight) {
            if (p < 0 || p > 1000) throw std::invalid_argument("traffic prior out of range");
            total += p;
        }
        if (total != 1000) throw std::invalid_argument("invalid traffic mass");
    }
    std::array<Stop, stops> grid{};
    for (int j = 0; j < stops; ++j) {
        auto& row = grid[j];
        row.index = j;
        if (seen.sighted >= 0) row.signal = double(seen.sighted == j);
        else if (!seen.contains(j)) row.signal = (j < stops / 2) == bool(bulletin) ? .8 : .2;
    }

    bool supported = false;
    const auto fit = [&](const Belief* prior) {
        return mix::infer<stops>(stops, 1., grid,
            [&](Stop& row) {
                return mix::Row<stops>{row.shares, row.hidden, row.marginal, double(seen.contains(row.index))};
            },
            [&](const Stop& row, std::size_t i) {
                const double step = prior ? g.transition[i][row.index] : double(int(i) == row.index);
                if (!(step >= 0. && step <= 1.)) throw std::logic_error("invalid transition");
                if (prior && prior->weight[i] && step > 0 && row.signal > 0) supported = true;
                return mix::Component{step * row.signal, 0.};
            },
            [&](std::size_t i, const mix::Totals& totals) {
                return totals.weight * (prior ? prior->weight[i] / 1000. : 1. / stops);
            },
            [](const Stop&, std::size_t, double, double, mix::LogMass&) {});
    };

    TrafficEstimate out;
    auto posterior = fit(previous);
    if (!posterior && previous && !supported) {
        // Zero surviving support after quantization. Use a fresh uniform
        // prior over current stops, without fabricating a previous location.
        out.recovered = true;
        posterior = fit(nullptr);
    }
    if (!posterior) throw std::logic_error("no stop agrees with this survey");
    if (previous && !out.recovered) out.previous = *posterior;
    for (const auto& row : grid) {
        out.current[row.index] = row.marginal;
        for (int i = 0; i < stops; ++i)
            out.unseen += row.hidden[i] * (*posterior)[i];
    }
    if (std::abs(out.unseen - double(seen.sighted < 0)) > 1e-12)
        throw std::logic_error("inconsistent hidden traffic mass");
    return out;
}

} // namespace dispatch
