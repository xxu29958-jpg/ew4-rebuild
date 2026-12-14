#include "rules.hpp"

#include "allocation.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <stdexcept>
#include <tuple>

namespace dispatch {

int arrival_day(const Path& path, int day, int load, int site, int curb, int dock) {
    if (site < 0 || site >= stops) throw std::out_of_range("invalid traffic location");
    const int jam = (path.trace & (1u << site)) != 0;
    const int extra = jam + int(curb < std::min(80, 6 * path.distance + 6 * load))
                          + int(dock < 9 * load + 9 * jam);
    return day + shifts(path.distance) + extra;
}

Outcome settlement(int arrival, int due, bool first) {
    if (arrival > due) return Outcome::late;
    return first ? Outcome::delivered : Outcome::beaten;
}

namespace {
struct Hash {
    Key value;
    template<class... T>
    void add(T... fields) { ((value = math::combine64(value, static_cast<Key>(fields))), ...); }
    void job(Job j) { add(j.id, j.to, j.load, j.due, j.fare); }
    void belief(const Belief& b) {
        add(b.entropy);
        for (int w : b.weight) add(w);
    }
};

Hash public_hash(const Network& g, const Market& b) {
    Hash h{checksum(rules_id)};
    h.add(g.identity, b.day, b.turn, b.initiative, b.bulletin);
    for (auto j : b.jobs) h.job(j);
    for (auto& f : b.firms) {
        h.add(f.cash, f.paid, f.revenue, f.sent, f.served, f.late, f.beaten);
        for (const auto& v : f.vans) {
            h.add(v.at, v.start, v.bill, v.arrival, v.first);
            h.job(v.job);
        }
    }
    return h;
}

void open_day(const Network& g, World& s) {
    auto& b = s.market;
    if (b.day) {
        auto& exits = g.roads[s.jam];
        const int roll = s.traffic.next_int(int(exits.size()) * 2);
        if (roll < int(exits.size())) s.jam = exits[roll].to;
    }
    b.bulletin = int((s.jam < stops / 2) == s.traffic.chance(80));
    for (int side : {0, 1}) {
        s.beliefs[side] = observe(g, b, s.beliefs[side], s.jam, side);
        if (b.day) b.firms[side].cash += refill;
    }
    std::array<int, stops> dest;
    std::iota(dest.begin(), dest.end(), 0);
    for (int i = 0; i < batch; ++i) {
        std::swap(dest[i], dest[i + s.demand.next_int(stops - i)]);
        const int load = 1 + s.demand.next_int(3);
        const int time = 1 + s.demand.next_int(4);
        const int fare = 11 + 3 * load + 2 * (4 - time) + s.demand.next_int(12);
        b.jobs[i] = {b.day * batch + i, dest[i], load, b.day + time, fare};
    }
}

// Both sides buy the trip at commitment. The same six slots get the same
// number of traffic draws each day, including idle and already busy vans.
void depart(const Network& g, World& s) {
    auto& b = s.market;
    std::array<Van*, batch> leading{};
    for (int side : {b.initiative, 1 - b.initiative}) {
        for (auto& v : b.firms[side].vans) {
            const int curb = s.traffic.next_int(100);
            const int dock = s.traffic.next_int(100);
            if (!v.busy() || v.arrival != 0) continue;
            const auto& path = g.path(v.at, v.job.to);
            v.arrival = arrival_day(path, b.day, v.job.load, s.jam, curb, dock);
            auto& best = leading.at(v.job.id % batch);
            // A tie goes to the public first bidder. A missed deadline
            // never pays, even if nobody else attempted this job.
            if (!best || v.arrival < best->arrival) {
                if (best) best->first = false;
                v.first = true;
                best = &v;
            }
        }
    }
}

bool arrive(Market& b, std::vector<Receipt>* arrivals) {
    bool pending = false;
    for (int side : {0, 1}) {
        auto& f = b.firms[side];
        for (int k = 0; k < fleet; ++k) {
            auto& v = f.vans[k];
            if (!v.busy()) continue;
            if (v.arrival > b.day) {
                pending = true;
                continue;
            }
            const auto result = settlement(v.arrival, v.job.due, v.first);
            if (result == Outcome::late) {
                ++f.late;
            } else if (result == Outcome::beaten) {
                ++f.beaten;
            } else {
                ++f.served;
                f.revenue += v.job.fare;
                f.cash += v.job.fare;
            }
            if (arrivals) arrivals->push_back({side, k, b.day, v, result});
            v = Van{v.job.to};
        }
    }
    return pending;
}
} // namespace

World start(const Network& g, Key seed, int first) {
    if (first < 0 || first > 1) throw std::invalid_argument("bad initiative");
    World s{};
    s.market.initiative = first;
    s.traffic.state = math::mix64(seed ^ 0x55213c9aULL);
    s.demand.state = math::mix64(seed ^ 0x9bf8964aULL);
    s.jam = s.traffic.next_int(stops);
    for (int i : {0, 1}) for (auto& v : s.market.firms[i].vans) v.at = g.depot[i];
    open_day(g, s);
    return s;
}

View view(const Network& g, const World& s) {
    const auto& belief = s.beliefs[s.market.actor()];
    Hash h = public_hash(g, s.market);
    h.belief(belief);
    return {s.market, belief, math::mix64(h.value)};
}

bool consistent(const Network& g, const View& v) {
    Hash h = public_hash(g, v.market);
    h.belief(v.belief);
    return math::mix64(h.value) == v.key;
}

Key fingerprint(const Network& g, const World& s) {
    Hash h = public_hash(g, s.market);
    for (auto& belief : s.beliefs) h.belief(belief);
    h.add(s.jam, s.demand.state, s.traffic.state);
    return math::mix64(h.value);
}

int shifts(int minutes) { return std::max(1, (minutes + 3) / 4); }
int price(const Network& g, int from, Job job) {
    return 2 + job.load + g.minutes(from, job.to);
}

Invoice quote(const Network& g, const Market& b, const Manifest& loads) {
    if (b.finished()) return {Status::over};
    const auto& f = b.firms[b.actor()];
    math::Claims<2, int> booked;
    Invoice out;
    for (int k = 0; k < fleet; ++k) {
        const int id = loads[k];
        if (id == -1) continue;
        if (id < 0 || b.jobs[id % batch].id != id) return {Status::unknown};
        if (f.vans[k].busy()) return {Status::unavailable};
        if (!booked.assign(id)) return {Status::duplicate};
        const Job job = b.jobs[id % batch];
        if (job.load > capacity[k]) return {Status::heavy};
        const int from = f.vans[k].at;
        if (b.day + shifts(g.minutes(from, job.to)) > job.due) return {Status::deadline};
        out.bills[k] = price(g, from, job);
        out.cost += out.bills[k];
        ++out.count;
        if (!booked.add({out.bills[k], job.load})) throw std::logic_error("negative booking");
    }
    if (!booked.fits({out.cost, loading_limit})) return {Status::capacity};
    if (!booked.fits({f.cash, loading_limit})) return {Status::cash};
    return out;
}

Status submit(const Network& g, World& s, const Command& order, std::vector<Receipt>* arrivals) {
    auto& b = s.market;
    if (b.finished()) return Status::over;
    if (order.side != b.actor()) return Status::authority;
    if (order.turn != b.turn || order.view != view(g, s).key) return Status::stale;
    const auto invoice = quote(g, b, order.loads);
    if (invoice.status != Status::accepted) return invoice.status;
    auto& f = b.firms[order.side];
    f.paid += invoice.cost;
    f.cash -= invoice.cost;
    f.sent += invoice.count;
    for (int k = 0; k < fleet; ++k) if (order.loads[k] >= 0) {
        auto& v = f.vans[k];
        v.job = b.jobs[order.loads[k] % batch];
        v.start = b.day;
        v.bill = invoice.bills[k];
        v.arrival = 0;
    }
    if (++b.turn % 2 == 0) {
        depart(g, s);
        do {
            ++b.day;
        } while (arrive(b, arrivals) && b.finished());
        if (!b.finished()) open_day(g, s);
    }
    return Status::accepted;
}

std::string_view describe(Status status) {
    static constexpr std::array labels{"accepted", "closed", "authority", "stale", "busy", "unknown_job",
        "duplicate", "van_capacity", "unreachable_deadline", "dock_capacity", "cash"};
    return labels.at(static_cast<std::size_t>(status));
}

std::string audit(const Market& b) {
    if (b.turn < 0 || b.turn > 2 * days || (!b.finished() && b.turn / 2 != b.day)) return "calendar";
    for (const auto& f : b.firms) {
        if (f.cash < 0 || f.cash != initial_cash + std::min(days - 1, b.day) * refill + f.profit())
            return "cash settlement";
        int busy = 0;
        for (auto& v : f.vans) if (v.busy()) {
            if (b.finished() || (v.arrival && v.arrival <= b.day) ||
                (!v.arrival && (b.turn % 2 == 0 || v.start != b.day))) return "stale trip";
            ++busy;
        }
        if (busy + f.served + f.late + f.beaten != f.sent) return "trip accounting";
    }
    return {};
}

} // namespace dispatch
