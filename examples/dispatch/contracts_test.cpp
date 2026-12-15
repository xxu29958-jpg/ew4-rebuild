// A second decision rule over the real Relay transport, observations and settlement.
// A one-use brokerage voucher cannot fund transport. The carrier and fee are
// invisible to traffic, public job availability and rival responses. They are
// visible to the buyer, the objective and the separate signed receipt.
#include "forward.hpp"

#include <iostream>
#include <set>
#include <string>

namespace dispatch {
namespace {
constexpr int voucher = 3;
struct Contract {
    Manifest loads;
    int carrier, fee;
    bool operator==(const Contract&) const = default;
};

int fee(const View& v, Manifest loads, int carrier) {
    if (loads == idle && carrier == -1) return 0;
    if (loads != idle && (carrier == 0 || carrier == 1))
        return 1 + ((static_cast<int>(v.key % 3) + encode(loads) + carrier) % 3);
    if (loads != idle && carrier == 2) return voucher + 1;
    throw std::logic_error("unknown carrier");
}

void require(bool valid, const char* why) {
    if (!valid) throw std::logic_error(why);
}

struct Account {
    int left = voucher;
    int signed_by = -2;
    bool sign(const Network& g, World& w, const View& v, const std::vector<Contract>& book,
              const Contract& c) {
        if (signed_by != -2 || c.fee > left || std::find(book.begin(), book.end(), c) == book.end() ||
            c.fee != fee(v, c.loads, c.carrier)) return false;
        const Command order{v.key, v.market.turn, v.market.actor(), c.loads};
        if (submit(g, w, order) != Status::accepted) return false;
        left -= c.fee;
        signed_by = c.carrier;
        return true;
    }
};

struct Broker : forward::Model {
    using Key = std::pair<Manifest, int>;
    const std::vector<Contract>& book;
    bool share;

    const Contract& terms(const Offer& o) const { return book.at(o.id); }
    bool legal(const Offer& o) const {
        const auto& c = terms(o);
        return c.loads == o.loads && c.fee == fee(v, c.loads, c.carrier) && c.fee <= voucher &&
               forward::Model::legal(o);
    }
    Key key(const Offer& o) const { return {o.loads, terms(o).carrier}; }
    int key(const forward::Branch& b) const { return b.action; }
    bool same_projection(const Offer& a, const Offer& b) const {
        return share && a.loads == b.loads;
    }
    int common_prefix(const Key& a, const Key& b) const {
        return forward::common_load_prefix(a.first, b.first);
    }
    search::RiskAdjustment adjustment(const Offer& o) const {
        auto objective = risk();
        objective.transition_cost = terms(o).fee;
        return objective;
    }
    search::RiskScore score(const Offer& o, std::vector<int> values) const {
        return search::summarize_risk(std::move(values), adjustment(o));
    }
    void rank(Offer& o) const {
        o.total_score = adjustment(o)(o.expected_belief_score, o.worst_belief_score);
    }
    void finish_screen(Offer& o, int value) const {
        forward::Model::finish_screen(o, value);
        rank(o);
    }
};

template<class... T>
void row(char type, T... fields) {
    std::cout << type;
    ((std::cout << ' ' << fields), ...);
    std::cout << '\n';
}

// Exercise every alternative on its own copy. Never use the outcome here
// to generate, admit, rank or break a tie between real bids.
void settle(const Network& g, const World& initial, const View& v, const std::vector<Contract>& book,
            const Decision& d) {
    const auto prior = fingerprint(g, initial);
    std::map<Manifest, dispatch::Key> outcomes;
    for (const auto& o : d.candidates) {
        const auto& c = book.at(o.id);
        const auto q = quote(g, initial.market, c.loads);
        require(q.status == Status::accepted && q.cost == o.bill, "invalid freight quote");
        auto copy = initial;
        Account account;
        auto altered = c;
        --altered.fee;
        require(!account.sign(g, copy, v, book, altered), "forged discount");
        auto stale = v;
        ++stale.market.turn;
        require(!account.sign(g, copy, stale, book, c), "stale order");
        require(account.left == voucher && account.signed_by == -2 && fingerprint(g, copy) == prior,
                "rejection changed account or world");
        const bool accepted = account.sign(g, copy, v, book, c);
        const auto after = fingerprint(g, copy);
        require(accepted == o.feasible, "feasibility changed at submit");
        if (accepted) {
            require(account.signed_by == c.carrier && account.left == voucher - c.fee, "wrong receipt");
            const auto& firm = copy.market.firms.at(d.side);
            const auto& before = initial.market.firms.at(d.side);
            require(firm.paid == before.paid + q.cost && firm.cash == before.cash - q.cost,
                    "misbilled freight");
            require(outcomes.try_emplace(c.loads, after).first->second == after, "carrier affected transport");
            require(!account.sign(g, copy, v, book, c) && account.left == voucher - c.fee &&
                    fingerprint(g, copy) == after, "duplicate charge");
        } else {
            require(after == prior && account.left == voucher && account.signed_by == -2 &&
                    !o.nodes_evaluated && c.fee > voucher, "unfunded bid consumed resources");
        }
        row('O', o.id, encode(o.loads), c.carrier, c.fee, o.feasible, o.allocator_stage_reached,
            o.root_visits, o.nodes_evaluated, o.id == d.chosen_candidate_id, o.base_score,
            o.expected_belief_score, o.worst_belief_score, o.total_score,
            q.cost, account.left, account.signed_by, after);
    }
}

// Only continue changed commitments. The voucher is for the opening
// contract only. Both firms then use the unchanged Relay planner.
void follow(const Network& g, const World& initial, const View& v, const std::vector<Contract>& book,
            const Contract& winner, int seed, bool share, Policy p) {
    Account wallet;
    auto world = initial;
    require(wallet.sign(g, world, v, book, winner), "unsigned opening");
    const auto& b = world.market;
    while (!b.finished()) {
        const auto before = fingerprint(g, world);
        const auto d = decide(g, view(g, world), p);
        const auto& firm = b.firms.at(d.side);
        const auto paid = firm.paid;
        require(submit(g, world, d.order()) == Status::accepted && firm.paid == paid + d.winner().bill,
                "bad continuation");
        require(audit(b).empty(), "unbalanced continuation");
        row('A', g.name, seed, share, d.turn, d.side, encode(d.winner().loads), d.nodes_evaluated,
            d.winner().bill, before, fingerprint(g, world));
    }
    for (int i : {v.market.actor(), 1 - v.market.actor()}) {
        const auto& f = b.firms.at(i);
        row('F', g.name, seed, share, i, f.sent, f.served, f.late, f.beaten, f.paid, f.revenue,
            f.cash, i == v.market.actor() ? voucher - wallet.left : 0, world.traffic.state, world.demand.state);
    }
}

void exercise(const Network& g, int seed) {
    const auto initial = start(g, seed, seed % 2);
    const auto v = view(g, initial);
    Policy p;
    p.extra = false;
    Cost preparation{};
    const Catalog market(g, v, p, preparation);
    const auto routes = generate(market, preparation);
    std::vector<Contract> book;
    std::vector<Offer> all;
    std::set<Manifest> seen;
    for (auto route : routes) {
        require(route.feasible && seen.insert(route.loads).second, "malformed route book");
        const auto m = route.loads;
        for (int carrier = m == idle ? -1 : 0; carrier <= (m == idle ? -1 : 2); ++carrier) {
            const Contract c{m, carrier, fee(v, m, carrier)};
            route.id = static_cast<int>(book.size());
            route.feasible = c.fee <= voucher;
            book.push_back(c);
            all.push_back(route);
        }
    }
    require(seen.contains(idle), "lost wait option");
    int prior = -1;
    for (bool share : {false, true}) {
        Decision d;
        d.observation = v.key;
        d.side = v.market.actor();
        d.turn = v.market.turn;
        d.candidates = all;
        Broker model{{g, v, p, d.cost, {}}, book, share};
        search::Limits cfg{limit, replies, 2 * ordinary_width - 1, 0, 25, 0, false, true, false, false};
        search::schedule_portfolio(cfg, d.candidates, [&](std::size_t, const Offer& o) {
            return model.legal(o) ? search::Role::ordinary : search::Role::excluded;
        });
        require(cfg.staged == (routes.size() >= 5) && (!cfg.staged || cfg.screen_mode == 1),
                "unexpected allocator");
        search::run(model, cfg, d.candidates.size(), d);
        reconcile(d);
        require(model.legal(d.winner()) && d.order().loads == book.at(d.chosen_candidate_id).loads,
                "unavailable contract won");
        row('D', g.name, g.identity, seed, v.key, fingerprint(g, initial), share, d.side, routes.size(),
            d.screen_nodes_spent, d.contender_nodes_spent, d.final_nodes_spent,
            d.adjudication_finalists, d.adjudication_panel_draws);
        settle(g, initial, v, book, d);
        for (auto t : d.trials)
            row('T', int(t.phase), t.candidate, t.draw, t.before, t.after, t.limit, t.reused_depth,
                t.value, t.complete, t.shared_from);
        for (auto group : d.panels) row('P', int(group.phase), group.draw, group.size, group.complete);
        if (!share) {
            prior = d.chosen_candidate_id;
        } else if (prior != d.chosen_candidate_id) {
            follow(g, initial, v, book, book.at(prior), seed, false, p);
            follow(g, initial, v, book, book.at(d.chosen_candidate_id), seed, true, p);
        }
    }
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    for (const auto& g : dispatch::read_networks(argv[1]))
        for (int seed = 6100; seed < 6132; ++seed)
            dispatch::exercise(g, seed);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
