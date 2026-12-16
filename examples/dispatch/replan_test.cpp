// Observe both firms' actual transfers. In a separate copy at one order
// window, fix only the previously forecast set of carriers. Never bind an
// old job number or invent an offer to satisfy a missing comparison.
#include "comparison_test.hpp"
#include "continuation.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <iostream>
#include <string_view>

namespace dispatch {
namespace {
using comparison::check;
constexpr int first_review = 4, last_review = 11;

template<typename... T>
void record(const char* type, T... fields) {
    std::cout << type;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}

int active(const Manifest& m) {
    int result = 0;
    for (int k = 0; k < fleet; ++k) if (m[k] >= 0) result |= 1 << k;
    return result;
}

int reserved(int code) {
    if (code < 0) return -1;
    Manifest m;
    for (int i = fleet; i--;) {
        m[i] = code % (days*batch + 1) - 1;
        code /= days*batch + 1;
    }
    check(!code, "bad identifier");
    return active(m);
}

struct Liability {
    int until = -1;
    int carriers = -1;
};

struct Pivot {
    Manifest order;
    int slot = -1;
};

// Pure complete legality check in the alternative rule set. No transitions,
// no effect on proposal construction or actual selection.
Pivot comparison_for(const Network& g, const View& v, const Decision& d, Liability intent) {
    static_assert(fleet == 3);
    const auto& b = v.market;
    check(intent.until == b.turn && d.turn == b.turn && d.observation == v.key, "stale reference");
    int legal = 0, same_number = 0, same_assets = 0, quoted = 0, offered = 0;
    const auto match = [&](const Manifest& m) {
        if (intent.carriers < 0) return 0;
        const int bits = active(m);
        if (bits == intent.carriers) return 2;
        return int(std::popcount(unsigned(bits)) == std::popcount(unsigned(intent.carriers)));
    };
    auto job = [&](int k) { return k < 0 ? -1 : b.jobs[k].id; };
    for (int i = -1; i < batch; ++i) for (int j = -1; j < batch; ++j) for (int k = -1; k < batch; ++k) {
        Manifest m{job(i),job(j),job(k)};
        ++quoted;
        if (quote(g, b, m).status == Status::accepted) {
            ++legal;
            const int n = match(m);
            same_number += n > 0;
            same_assets += n > 1;
        }
    }
    for (const auto& o : d.candidates) offered += o.feasible && match(o.loads) == 2;
    const bool common = d.adjudicated.basis == search::Comparison::shared;
    search::ConditionalPath<2> path;
    if (common) {
        path = search::maximize_completions<2>(d.adjudicated.slots, d.chosen_candidate_id,
            [&](int i) { return match(d.candidates.at(i).loads); },
            [&](int i) { return d.candidates.at(i).total_score; },
            [&](int i, int) { return i == d.chosen_candidate_id; });
        check(path.levels[0].witness == d.chosen_candidate_id, "wrong unrestricted winner");
    }
    const auto& fixed = path.levels[2];
    check(fixed.support <= offered && (!offered || same_assets), "unsupported restriction");
    const bool change = fixed.witness >= 0 && fixed.witness != d.chosen_candidate_id;
    record("R", b.turn, d.side, intent.carriers, active(d.winner().loads), quoted, legal, same_number, same_assets,
           offered, common, path.levels[0].support, path.levels[1].support, fixed.support,
           path.cost(1).value_or(-1), path.cost(2).value_or(-1), change);
    if (!change) return {};
    return {d.candidates.at(fixed.witness).loads, fixed.witness};
}

void execute(const Network& g, World& w, const Command& c, const Decision* d) {
    const auto& b = w.market;
    const int t = b.turn;
    const int side = b.actor();
    const auto& f = b.firms[side];
    const auto q = quote(g,b,c.loads);
    check(q.status == Status::accepted, "invalid order");
    if (d) {
        check(d->nodes_evaluated == d->cost.simulated && d->nodes_evaluated <= limit && d->side == side &&
              d->winner().bill == q.cost && d->winner().loads == c.loads, "bad cost");
    }
    record("Q", t, b.day, side, encode(c.loads), q.cost, f.cash, d ? d->nodes_evaluated : 0,
           d ? d->cost.predictions : 0, d ? d->cost.preparations : 0, d ? d->winner().counter : -1);
    for (int k = 0; k < fleet; ++k) if (c.loads[k] >= 0) {
        const auto& j = b.jobs.at(c.loads[k] % batch);
        const int at = f.vans[k].at;
        record("D", b.day, side, k, j.id, at, j.to, q.bills[k], b.day+shifts(g.minutes(at,j.to)), j.due, j.fare);
    }
    std::vector<Receipt> receipts;
    check(submit(g,w,c,&receipts) == Status::accepted && audit(b).empty(), "bad settlement");
    for (const auto& r : receipts)
        record("A",r.day,r.side,r.van,r.trip.job.id,r.trip.job.to,r.trip.start,r.trip.arrival,int(r.result));
    if (b.turn%2 == 0 && !b.finished()) record("G",b.day,refill);
    for (int j : {0,1}) {
        const auto& firm = b.firms[j];
        record("F",t,j,firm.cash,firm.paid,firm.revenue,firm.served,firm.late,firm.beaten);
        for (int k=0;k<fleet;++k) {
            const auto& v=firm.vans[k];
            record("V",j,k,v.at,v.busy()?v.job.id:-1);
        }
    }
}

void session(const Network& g, Key seed, int index) {
    const Policy p;
    auto w = start(g,seed,int(seed&1));
    const auto& b = w.market;
    record("I",index,b.initiative,g.depot[0],g.depot[1],initial_cash);
    std::array<Liability,2> intents{};
    while (!b.finished()) {
        const auto v = view(g,w);
        const int side = b.actor();
        const auto d = decide(g,v,p);
        if (b.turn >= first_review && b.turn <= last_review) {
            const auto alt = comparison_for(g,v,d,intents[side]);
            if (alt.slot >= 0) {
                record("B",b.turn);
                const auto prefix = fingerprint(g,w);
                auto copy = w;
                execute(g,copy,{v.key,b.turn,side,alt.order},nullptr);
                while (!copy.market.finished()) {
                    auto continued = decide(g,view(g,copy),p);
                    execute(g,copy,continued.order(),&continued);
                }
                record("E",b.turn);
                check(fingerprint(g,w) == prefix && view(g,w).key == v.key, "prefix changed");
            }
        }
        intents[side] = {b.turn+2,reserved(d.winner().counter)};
        execute(g,w,d.order(),&d);
    }
    record("Z",index);
}
} // namespace
} // namespace dispatch

int main(int argc,char** argv) try {
    if (argc != 2 && argc != 3) return 2;
    const auto maps = dispatch::read_networks(argv[1]);
    int count=0;
    const auto started = std::chrono::steady_clock::now();
    auto run = [&](dispatch::Key key) {
        dispatch::session(maps.at((key >> 16) % maps.size()),key,count++);
    };
    if (argc == 3 && std::string_view(argv[2]) == "--keys") {
        dispatch::Key key;
        while (std::cin >> key) run(key);
        if (!std::cin.eof() || !count) return 2;
    } else {
        if (argc != 2) return 2;
        for (unsigned i = 0; i < 16; ++i) run(404704u + i * 45771u);
    }
    dispatch::record("TOTAL",count,std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now()-started).count());
    return std::cout ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
