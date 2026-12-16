// Same public market, both firms and the trained 96-node policy. The
// comparison branch pays less for at least as much load once, then lets
// both policies respond. It is a test of a proposed shortcut, not a rule.
#include "comparison_test.hpp"
#include "replenishment.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace dispatch {
namespace {
namespace funding = math::replenishment;
using comparison::check;

template<class... T>
void record(const char* type, T... fields) {
    std::cout << type;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}

int cargo(const Market& b, const Manifest& m) {
    int amount = 0;
    for (int id : m) if (id >= 0) amount += b.jobs.at(id % batch).load;
    return amount;
}

// Drop job and carrier exclusivity to construct a one-sided price bound.
// A real dispatch is a basket but not every basket is a dispatch.
struct Pool {
    std::vector<funding::Lot> lots;
    int available = 0;
    Pool(const Network& g, const Market& b) {
        for (int i = 0; i < fleet; ++i) {
            if (b.firms[b.actor()].vans[i].busy()) continue;
            ++available;
            for (const auto& job : b.jobs) {
                Manifest single = idle;
                single[i] = job.id;
                const auto q = quote(g, b, single);
                if (q.status == Status::accepted)
                    lots.push_back({job.load, q.cost, i * batch + job.id % batch});
            }
        }
    }
};

struct Choice {
    int bill = -1;
    Manifest loads = idle;
};

Choice test(const Network& g, const View& v, const Decision& d) {
    static_assert(fleet == 3);
    const auto& b = v.market;
    check(d.side == b.actor() && v.key == d.observation, "wrong authority");
    const auto& chosen = d.winner();
    const int load = cargo(b, chosen.loads);
    const int cash = b.firms[d.side].cash;
    Pool pool(g, b);
    const funding::Purse funds[]{{cash, pool.lots}};
    std::array<Choice, loading_limit + 1> best;
    auto id = [&](int i) { return i < 0 ? -1 : b.jobs[i].id; };
    int quoted = 0, legal = 0;
    for (int i = -1; i < batch; ++i) for (int j = -1; j < batch; ++j) for (int k = -1; k < batch; ++k) {
        Manifest m{id(i), id(j), id(k)};
        ++quoted;
        const auto price = quote(g, b, m);
        if (price.status != Status::accepted) continue;
        ++legal;
        const int amount = cargo(b, m);
        for (int volume = 0; volume <= amount; ++volume) {
            auto& out = best.at(volume);
            if (out.bill < 0 || price.cost < out.bill) out = {price.cost, m};
        }
    }
    int absent = 0, disproved = 0, tight = 0, misses = 0;
    std::uint64_t comparisons = 0;
    for (int volume = 1; volume <= loading_limit; ++volume) {
        const auto price = funding::quote_limited(volume, cash, funds, pool.available);
        const auto floor = funding::relaxed_price(volume, cash, funds, pool.available);
        comparisons += price.comparisons;
        const int valid = best.at(volume).bill;
        const bool available = price.status == funding::Status::covered;
        check(price.status != funding::Status::unknown, "unresolved relaxation");
        if (available) check(floor.status != funding::Status::insufficient && floor.price_floor <= price.cost,
                             "unsafe cheap test");
        if (valid < 0) {
            ++absent;
            disproved += !available;
        } else {
            check(available && price.cost <= valid, "lost a feasible load");
            tight += price.cost == valid;
            misses += price.cost < valid;
        }
    }
    const auto alt = best.at(load);
    check(alt.bill >= 0 && alt.bill <= chosen.bill, "missing selected dispatch");
    record("R", b.turn, d.side, quoted, legal, absent, disproved, tight, misses, comparisons, load,
           chosen.bill, alt.bill, cargo(b, alt.loads), pool.lots.size(), pool.available);
    return alt;
}

struct Account {
    int prior = initial_cash;
    std::vector<funding::Period> payments;
    void pay(int money, int price) {
        check(money >= prior && price <= money, "past-due deposit");
        payments.push_back({money - prior, price});
        prior = money - price;
    }
    int required(bool guaranteed) const {
        auto path = payments;
        check(path.size() == days, "incomplete path");
        if (guaranteed) for (int day = 0; day < days; ++day) path[day].inflow = day ? refill : 0;
        const auto x = funding::minimum_opening(path, std::numeric_limits<int>::max());
        int deficit = 0, needed = 0;
        for (const auto& t : path) {
            deficit += t.demand - t.inflow;
            needed = std::max(needed, deficit);
        }
        check(x.status == funding::Status::covered && x.opening == needed, "wrong credit sequence");
        return needed;
    }
};

struct Tape {
    std::array<Account, 2> cash;
    int decisions = 0, nodes = 0;
    void execute(const Network& g, World& w, Command c, const Decision* d) {
        if (d) {
            reconcile(*d);
            check(d->nodes_evaluated <= limit && d->order() == c, "bad policy accounting");
            ++decisions;
            nodes += d->nodes_evaluated;
        }
        auto& b = w.market;
        auto quote_now = quote(g, b, c.loads);
        check(quote_now.status == Status::accepted, "not an offer");
        cash[c.side].pay(b.firms[c.side].cash, quote_now.cost);
        const int prior = b.firms[c.side].paid;
        check(submit(g, w, c) == Status::accepted && b.firms[c.side].paid == prior + quote_now.cost &&
              audit(b).empty(), "execution drift");
    }
    void finish(const World& w, int scenario, int extra) const {
        check(w.market.finished(), "unfinished day");
        for (int j = 0; j < 2; ++j) {
            const auto& f = w.market.firms[j];
            int required = cash[j].required(false);
            int fixed_only = cash[j].required(true);
            check(required <= initial_cash && required <= fixed_only, "invalid starting cash");
            record("F", scenario, j, required, fixed_only, f.paid, f.revenue, f.profit(), f.served,
                   f.beaten, f.late, f.cash, decisions, nodes, extra);
        }
    }
};

void run(const Network& g, Key key, int index) {
    const Policy policy;
    auto w = start(g, key, int(key & 1));
    Tape main;
    bool tried = false;
    record("I", index);
    while (!w.market.finished()) {
        const auto v = view(g, w);
        const auto d = decide(g, v, policy);
        const auto alt = test(g, v, d);
        if (!tried && d.turn >= 4 && d.turn <= 11 && alt.bill < d.winner().bill) {
            tried = true;
            const auto original = fingerprint(g, w);
            const auto actor = d.side;
            record("B", d.turn, actor, d.winner().bill - alt.bill, main.decisions, main.nodes);
            auto other = w;
            Tape fork = main;
            fork.execute(g, other, {v.key, d.turn, actor, alt.loads}, nullptr);
            const auto shared = main.nodes;
            while (!other.market.finished()) {
                const auto next = decide(g, view(g, other), policy);
                fork.execute(g, other, next.order(), &next);
            }
            fork.finish(other, 1, fork.nodes - shared);
            check(fingerprint(g, w) == original, "branch contaminated source");
        }
        main.execute(g, w, d.order(), &d);
    }
    main.finish(w, 0, main.nodes);
    record("Z", index);
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc != 2 && argc != 3) return 2;
    const auto maps = dispatch::read_networks(argv[1]);
    int n = 0;
    auto run = [&](dispatch::Key s) { dispatch::run(maps.at((s >> 17) % maps.size()), s, n++); };
    if (argc == 3 && std::string_view(argv[2]) == "--keys") {
        dispatch::Key s;
        while (std::cin >> s) run(s);
        if (!std::cin.eof() || !n) return 2;
    } else {
        if (argc != 2) return 2;
        for (unsigned i = 0; i < 12; ++i) run(805304u + i * 185477u);
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
