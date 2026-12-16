// Compare releasing one free van vs holding it back once, then resume
// both ordinary policies. No fourth van, altered rule or private draw.
#include "comparison_test.hpp"
#include "matching.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <string_view>
#include <vector>

namespace dispatch {
namespace {
namespace match = math::matching;
using comparison::check;

template<class... T>
void record(const char* type, T... fields) {
    std::cout << type;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}

int potential(const Market& b, const Manifest& m, int bill) {
    // Optimistic full payment, conditional on punctual, uncontested delivery.
    int value = -bill;
    for (int id : m) if (id >= 0) value += b.jobs[id % batch].fare;
    return value;
}

struct Pair {
    int extra = -1;
    Manifest limited = idle, open = idle;
};

Pair compare(const Network& g, const View& v, const Decision& d) {
    static_assert(fleet == 3);
    check(v.key == d.observation && d.side == v.market.actor(), "different authority");
    const auto& b = v.market;
    const auto& firm = b.firms[d.side];
    std::array<match::Row, fleet> edges;
    int singles = 0;
    for (int k = 0; k < fleet; ++k) {
        edges[k].resize(batch);
        if (firm.vans[k].busy()) continue;
        for (int j = 0; j < batch; ++j) {
            Manifest single = idle;
            single[k] = b.jobs[j].id;
            const auto q = quote(g, b, single);
            ++singles;
            if (q.status == Status::accepted) edges[k][j] = potential(b, single, q.cost);
        }
    }
    // Offline exact check of the two legal menus. Never feed this
    // enumeration into the online policy or pick a winner from it.
    int best = 0, legal = 0, quotes = 0;
    std::array<int, fleet> without{};
    auto id = [&](int j) { return j < 0 ? -1 : b.jobs[j].id; };
    for (int i = -1; i < batch; ++i) for (int j = -1; j < batch; ++j) for (int k = -1; k < batch; ++k) {
        const Manifest m{id(i), id(j), id(k)};
        ++quotes;
        const auto q = quote(g, b, m);
        if (q.status != Status::accepted) continue;
        ++legal;
        const int value = potential(b, m, q.cost);
        best = std::max(best, value);
        for (int t = 0; t < fleet; ++t) if (m[t] < 0) without[t] = std::max(without[t], value);
    }
    record("R", d.turn, d.side, singles, quotes, legal, best, potential(b, d.order().loads, d.winner().bill));
    Pair out;
    for (int t = 0; t < fleet; ++t) {
        if (firm.vans[t].busy()) continue;
        std::array<int, fleet> order{};
        std::vector<match::Row> base;
        for (int k = 0; k < fleet; ++k) if (k != t && !firm.vans[k].busy()) {
            order[base.size()] = k;
            base.push_back(edges[k]);
        }
        order[base.size()] = t;
        auto recover = [&](std::span<const int> owners) {
            Manifest m = idle;
            for (int j = 0; j < batch; ++j)
                if (owners[j] >= 0) m[order[owners[j]]] = b.jobs[j].id;
            return m;
        };
        match::Work work;
        match::Market m(batch, base, work);
        const auto change = m.marginal(edges[t], work);
        const auto reduced = recover(m.owners());
        const auto full = recover(m.assign(edges[t], work));
        const auto q = quote(g, b, reduced), q2 = quote(g, b, full);
        const auto optimistic = m.value() + change.gross;
        check(m.value() >= without[t] && optimistic >= best, "lost dispatch");
        const bool left = q.status == Status::accepted, right = q2.status == Status::accepted;
        if (left) check(without[t] == m.value() && potential(b,reduced,q.cost) == without[t], "bad removal");
        if (right) check(best == optimistic && potential(b,full,q2.cost) == best, "bad admission");
        record("Q", d.turn, t, m.value(), change.gross, without[t], best-without[t],
               describe(q.status), describe(q2.status), work.bids, work.displacements, work.scans);
        // First certified change in index order. No reference optimum,
        // future event or other player's private information is consulted.
        if (out.extra < 0 && left && right && change.gross > 0) out = {t, reduced, full};
    }
    return out;
}

struct Tape {
    int scenario{}, calls{}, nodes{};
    void execute(const Network& g, World& w, Command c, const Decision* d) {
        if (d) {
            check(d->nodes_evaluated <= limit && d->order() == c, "policy drift");
            reconcile(*d);
            ++calls;
            nodes += d->nodes_evaluated;
        }
        auto& b = w.market;
        const auto bill = quote(g, b, c.loads);
        const auto paid = b.firms[c.side].paid;
        std::vector<Receipt> arrived;
        check(bill.status == Status::accepted && submit(g,w,c,&arrived) == Status::accepted &&
              b.firms[c.side].paid == paid + bill.cost && audit(b).empty(), "invalid execution");
        record("D", scenario, c.turn, c.side, c.loads[0], c.loads[1], c.loads[2],
               bill.cost, d ? d->nodes_evaluated : 0);
        for (const auto& a : arrived)
            record("A", scenario, a.side, a.van, a.day, a.trip.job.id, static_cast<int>(a.result),
                   a.result == Outcome::delivered ? a.trip.job.fare : 0);
    }
    void finish(const World& w) const {
        check(w.market.finished(), "incomplete");
        for (int k = 0; k < 2; ++k) {
            const auto& f = w.market.firms[k];
            check(f.served+f.late+f.beaten == f.sent, "unsettled delivery");
            record("F", scenario, k, f.paid, f.revenue, f.profit(), f.served, f.late, f.beaten, f.cash, calls, nodes);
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
        const auto alt = compare(g, v, d);
        if (!tried && d.turn >= 4 && d.turn <= 11 && alt.extra >= 0) {
            tried = true;
            const auto original = fingerprint(g, w);
            record("B", d.turn, d.side, alt.extra);
            check(alt.limited[alt.extra] == -1 && alt.open[alt.extra] != -1, "offer not used");
            for (int j : {1, 2}) {
                const auto loads = j == 1 ? alt.limited : alt.open;
                if (loads == d.order().loads) {
                    record("S", j, 0);
                    continue;
                }
                auto other = w;
                Tape fork{j};
                fork.execute(g, other, {v.key, d.turn, d.side, loads}, nullptr);
                while (!other.market.finished()) {
                    const auto next = decide(g, view(g, other), policy);
                    fork.execute(g, other, next.order(), &next);
                }
                fork.finish(other);
                check(fingerprint(g, w) == original, "source drift");
            }
        }
        main.execute(g,w,d.order(),&d);
    }
    main.finish(w);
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
        for (unsigned i = 0; i < 12; ++i) run(92054u + i * 11597u);
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
