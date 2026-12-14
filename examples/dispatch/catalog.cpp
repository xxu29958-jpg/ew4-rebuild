#include "catalog.hpp"

#include "allocation.hpp"
#include "assignment.hpp"
#include "forecast.hpp"
#include "partition.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <tuple>

namespace dispatch {
namespace {

constexpr int scale = 10;

// Fare discounted for time and reliability. Cash is charged separately.
// The trained and fixed variants use identical units and control flow.
int future(int fare, int duration, const Estimate& y, const Policy& policy) {
    const double discount = std::max(.5, 1. - policy.decay * (duration - 1 + 3. * y.delay) / 100.);
    const double uncertainty = policy.tail * (y.probability_sd + y.delay_sd * .15) / 100.;
    return int(std::lround(scale * math::binary_value(std::max(0., y.on_time - uncertainty),
                                                    fare * discount, 0.)));
}

int opportunity_cost(const Market& b, int balance, const Policy& p) {
    return b.day + 1 >= days ? 0 : std::max(0, p.reserve - balance) * 3;
}

struct Reachable {
    const Catalog& table;
    int van;
    std::vector<int>& found;
    bool eligible(const Lane& lane) const { return lane.admissible; }
    int priority(const Lane& lane) const { return lane.value; }
    int tie_key(const Lane& lane) const { return lane.id; }
    int arrival(const Lane& lane) const { return lane.duration; }
    bool allow_recovery() const { return false; }
    bool excluded(const Lane& lane) const { return !lane.admissible; }
    bool recheck(const Lane& lane) const {
        Manifest m = idle;
        m[van] = lane.id;
        return quote(table.map, table.observation.market, m).status == Status::accepted;
    }
    void select(const Lane& lane) { found.push_back(lane.id); }
    void defer(const Lane& lane) { select(lane); }
};
} // namespace

Catalog::Catalog(const Network& g, const View& v, Policy p, Cost& cost)
    : map(g), observation(v), policy(p) {
    ++cost.preparations;
    const auto& b = v.market;
    const auto& f = b.firms[b.actor()];
    std::array<math::WeightedSite, batch> sites{};
    for (int i = 0; i < batch; ++i) sites[i] = {b.jobs[i].to, 0, b.jobs[i].fare};
    const auto dist = [&](int x, int y) { return g.minutes(x, y) + g.minutes(y, x); };
    const auto groups = math::two_medoids(sites, 6, dist);
    for (int i = 0; i < batch; ++i) {
        region[i] = groups.nearest(sites[i].vertex, 0, dist);
        pressure[region[i]] += sites[i].weight;
    }
    math::Amounts<1> available{std::max(0, f.cash - policy.reserve)};
    math::apportion(available, std::array{0, 1}, [&](int zone) { return pressure[zone]; },
        [&](int zone, auto share) { allowance[zone] = share[0]; });
    for (int k = 0; k < fleet; ++k) {
        for (int i = 0; i < batch; ++i) {
            const auto& j = b.jobs[i];
            Manifest m = idle;
            m[k] = j.id;
            const Invoice check = quote(g, b, m);
            if (check.status != Status::accepted) continue;
            auto& lane = lanes[k][i];
            lane.admissible = true;
            lane.id = j.id;
            lane.duration = shifts(g.minutes(f.vans[k].at, j.to));
            lane.region = region[i];
            lane.estimate = estimate(inputs(g, v, k, j), policy.trained);
            cost.predictions += lane.estimate.learned;
            lane.contested = std::ranges::any_of(b.firms[1 - b.actor()].vans, [&](const Van& rival) {
                return rival.busy() && rival.job.id == j.id;
            });
            lane.value = future(j.fare, lane.duration, lane.estimate, policy) - scale * check.cost;
            if (lane.contested) lane.value -= j.fare * (100 - policy.contest) / 25;
        }
        options[k].push_back(-1);
        Reachable filter{*this, k, options[k]};
        search::assign_reachable(lanes[k], batch, {batch, batch, 1, 1, 100}, filter);
    }
}

int Catalog::merit(const Manifest& loads, bool review) const {
    const auto& b = observation.market;
    const auto bill = quote(map, b, loads);
    if (bill.status != Status::accepted) throw std::logic_error("ranking illegal dispatch");
    int value = -opportunity_cost(b, b.firms[b.actor()].cash - bill.cost, policy);
    std::array<int, 2> used{};
    for (int k = 0; k < fleet; ++k) if (loads[k] >= 0) {
        const auto& lane = lanes[k][loads[k] % batch];
        value += lane.value;
        used[lane.region] += bill.bills[k];
        if (review) {
            // Extra exposure when a rival can depart this afternoon from
            // a closer site. This is a public opportunity, not a paid ply.
            const auto& j = b.jobs[lane.id % batch];
            if (!lane.contested && !(b.turn & 1)) for (int t = 0; t < fleet; ++t) {
                const auto& rival = b.firms[1 - b.actor()].vans[t];
                if (!rival.busy() && capacity[t] >= j.load &&
                    shifts(map.minutes(rival.at, j.to)) < lane.duration) {
                    value -= 2 * j.fare;
                    break;
                }
            }
        }
    }
    for (int i : {0, 1}) value -= std::max(0, used[i] - allowance[i]);
    return value;
}

Manifest Catalog::assemble(Manifest order, Manifest primary, Manifest fallback) const {
    Manifest m = idle;
    for (int k : order) {
        for (int index : {primary[k], fallback[k]}) {
            m[k] = options[k].at(index);
            if (quote(map, observation.market, m).status == Status::accepted) break;
            m[k] = -1;
        }
    }
    return m;
}

std::vector<Manifest> Catalog::reactions() const {
    // Generate ordered, validated replies without predicting another market.
    std::map<Manifest, int> ranked;
    Manifest order{0, 1, 2};
    do {
        Manifest m = idle;
        for (int k : order) {
            for (int id : options[k]) if (id >= 0 && lanes[k][id % batch].value > 0) {
                m[k] = id;
                if (quote(map, observation.market, m).status == Status::accepted) break;
                m[k] = -1;
            }
        }
        ranked.emplace(m, merit(m, true));
    } while (std::next_permutation(order.begin(), order.end()));
    ranked.emplace(idle, merit(idle, true));
    std::vector<Manifest> rows;
    for (const auto& entry : ranked) rows.push_back(entry.first);
    std::sort(rows.begin(), rows.end(), [&](const auto& a, const auto& b) {
        if (ranked.at(a) != ranked.at(b)) return ranked.at(a) > ranked.at(b);
        return a < b;
    });
    if (rows.size() > replies) rows.resize(replies);
    return rows;
}

Offer proposal(const Catalog& book, Manifest loads, bool extra) {
    Offer out;
    out.loads = loads;
    out.extra = extra;
    const auto bill = quote(book.map, book.observation.market, loads);
    out.feasible = bill.status == Status::accepted;
    if (out.feasible) {
        out.bill = bill.cost;
        out.forecast = book.merit(loads, true);
    }
    return out;
}

int balance(const Network& g, const World& s, int perspective, const Policy& policy, Cost& cost,
            const Catalog* departures) {
    const auto& b = s.market;
    const auto firm_value = [&](int side) {
        const auto& f = b.firms[side];
        int value = scale * f.profit() - opportunity_cost(b, f.cash, policy);
        for (int k = 0; k < fleet; ++k) {
            const auto& v = f.vans[k];
            if (!v.busy()) continue;
            if (v.arrival > 0) {
                if (v.first && v.arrival <= v.job.due) {
                    const math::ArrivalValue credit{100, 0, 50, policy.decay};
                    value += credit(v.job.fare * scale, v.arrival - b.day);
                }
                continue;
            }
            // Both firms can see an announced bid. Use only the evaluating
            // side's belief, even to price the competitor's pending trip.
            Estimate y{};
            if (departures && side == perspective) {
                const auto& lane = departures->lanes[k][v.job.id % batch];
                if (!lane.admissible || lane.id != v.job.id) throw std::logic_error("unprepared departure");
                y = lane.estimate;
            } else {
                y = estimate(inputs(g, b, s.beliefs[perspective], v.at, v.job), policy.trained);
                cost.predictions += y.learned;
            }
            value += future(v.job.fare, shifts(g.minutes(v.at, v.job.to)), y, policy);
        }
        return value;
    };
    const int own = firm_value(perspective);
    const int rival = firm_value(1 - perspective);
    return own - (b.finished() ? rival : policy.contest * rival / 100);
}

} // namespace dispatch
