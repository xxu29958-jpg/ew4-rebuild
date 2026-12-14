#include "catalog.hpp"
#include "cover.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace dispatch {

RegionalReport audit_regions(const Catalog& book) {
    const auto& market = book.observation.market;
    if (market.finished()) throw std::invalid_argument("closed market");

    // A van accepts at most one job. All constraints in quote() are
    // downward closed on the jobs in a manifest. Each accepted lane thus
    // has a single-job quote. Retain the largest load per van and region.
    std::array<math::cover::Source, fleet> offers{};
    math::cover::Amount independent{};
    for (int k = 0; k < fleet; ++k) {
        for (int i = 0; i < batch; ++i) {
            const auto& lane = book.lanes[k][i];
            if (!lane.admissible) continue;
            auto& best = offers[k][lane.region][lane.region];
            best = std::max(best, market.jobs[i].load);
        }
        for (int a : {0, 1}) independent[a] += offers[k][a][a];
    }

    // Independent, offline reference: enumerate all (batch + 1)^fleet
    // manifests through the real booking rules, including idle vans.
    RegionalReport result;
    std::array<std::array<bool, loading_limit + 1>, loading_limit + 1> exact{};
    Manifest trial = idle;
    const auto visit = [&](auto&& self, int van) -> void {
        if (van < fleet) {
            trial[van] = -1;
            self(self, van + 1);
            for (const auto& job : market.jobs) {
                trial[van] = job.id;
                self(self, van + 1);
            }
            return;
        }
        if (quote(book.map, market, trial).status != Status::accepted) return;
        ++result.legal;
        math::cover::Amount loads{};
        for (int id : trial) {
            if (id < 0) continue;
            const int i = id % batch;
            loads[book.region[i]] += market.jobs[i].load;
        }
        for (int x = 0; x <= loads[0]; ++x)
            for (int y = 0; y <= loads[1]; ++y)
                exact[x][y] = true;
    };
    visit(visit, 0);

    // For each target below the loading limit, distinguish a hard miss on
    // one side, a shared van, a residual constraint and a genuine booking.
    for (int x = 0; x <= loading_limit; ++x) {
        for (int y = 0; x + y <= loading_limit; ++y) {
            const auto r = math::cover::evaluate(offers, {x, y});
            const bool alone = x <= independent[0] && y <= independent[1];
            const bool possible = r.answer == math::cover::Answer::possible;
            if (r.answer == math::cover::Answer::unknown || r.charges() > 63 ||
                (possible && !alone) || (exact[x][y] && !possible))
                throw std::logic_error("invalid regional upper bound");
            result.peak = std::max(result.peak, r.charges());
            result.cells.push_back(exact[x][y] ? '+' : possible ? '?' : alone ? '!' : '.');
        }
    }
    return result;
}

} // namespace dispatch
