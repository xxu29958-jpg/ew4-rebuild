// Offline probability check. Never sees World, the live generators, the
// opponent's observations, or a later command. Slots include idle vehicles.
#include "planner.hpp"

#include <array>
#include <iomanip>
#include <limits>
#include <ostream>
#include <stdexcept>

namespace dispatch {
namespace {
constexpr int scenarios_per_view = 96;
struct Tickets {
    int site{};
    std::array<int, 2 * fleet> curb{}, dock{};
};
struct Counts {
    int punctual{}, paid{}, delay{};
};

auto draw_panel(const View& v, Key& digest) {
    std::array<Tickets, scenarios_per_view> panel;
    unsigned number = 0;
    for (auto& draw : panel) {
        math::ScenarioStream stream(v.key, ++number);
        auto ticket = [&](Key bound) {
            const auto word = stream.next();
            digest = math::combine64(digest, word);
            return static_cast<int>(word % bound);
        };
        draw.site = jam_ticket(v.belief, ticket(1000));
        for (int i = 0; i < 2 * fleet; ++i) {
            draw.curb[i] = ticket(100);
            draw.dock[i] = ticket(100);
        }
    }
    return panel;
}
} // namespace

void scenarios(std::ostream& out, const Network& g, const View& v, const Manifest& jobs, bool trained) {
    const auto& b = v.market;
    if (!consistent(g, v) || quote(g, b, jobs).status != Status::accepted)
        throw std::logic_error("stale or illegal assignment");
    const int actor = b.actor();
    const bool second = actor != b.initiative;
    Key digest = 0;
    const auto panel = draw_panel(v, digest);
    out << "V\t" << b.turn << '\t' << actor << '\t' << v.key << '\t' << trained << '\t'
        << v.belief.entropy << '\t' << digest;
    for (int w : v.belief.weight) out << '\t' << w;
    out << '\n';
    for (int van = 0; van < fleet; ++van) {
        if (jobs[van] < 0) continue;
        const Job j = b.jobs.at(jobs[van] % batch);
        const int from = b.firms[actor].vans[van].at;
        const Path& path = g.path(from, j.to);
        const int slot = (second ? fleet : 0) + van;
        const auto& leader = b.firms[b.initiative].vans;
        int rival = -1;
        if (second) {
            for (int k = 0; k < fleet; ++k)
                if (leader[k].start == b.day && leader[k].job.id == j.id) rival = k;
        }
        Counts n;
        for (const auto& t : panel) {
            const auto arrival = [&](const Path& route, int k) {
                return arrival_day(route, b.day, j.load, t.site, t.curb[k], t.dock[k]);
            };
            const int day = arrival(path, slot);
            // A tie belongs to the party that has already committed.
            const bool first = rival < 0 || day < arrival(g.path(leader[rival].at, j.to), rival);
            const auto result = settlement(day, j.due, first);
            n.punctual += result != Outcome::late;
            n.paid += result == Outcome::delivered;
            n.delay += day - b.day - shifts(path.distance);
        }
        const auto y = estimate(inputs(g, v, van, j), trained);
        if (y.learned != trained) throw std::logic_error("unexpected predictor fallback");
        out << "T\t" << van << '\t' << j.id << '\t' << from << '\t' << j.to << '\t' << j.load
            << '\t' << j.due << '\t' << j.fare << '\t' << path.distance << '\t' << path.trace
            << '\t' << rival << '\t' << n.punctual << '\t' << (second ? n.paid : -1) << '\t' << n.delay
            << std::setprecision(std::numeric_limits<float>::max_digits10)
            << '\t' << y.on_time << '\t' << y.delay << '\n';
    }
}

} // namespace dispatch
