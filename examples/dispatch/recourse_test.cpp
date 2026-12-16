// One actual public decision three shifts before settlement. Use the full
// generated root menu, two independent scenario keys and the existing
// continuation menu. The rival's simulated response uses its catalog.
// Its real order comes from its own ordinary 96-transition planner.
#include "comparison_test.hpp"
#include "forward.hpp"
#include "recourse.hpp"

#include <chrono>
#include <iostream>
#include <map>
#include <string_view>

namespace dispatch {
namespace {
using comparison::check;
using search::RecourseRow;
using search::RecourseResult;

struct Program {
    Manifest first;
    int cost;
    std::vector<RecourseRow> samples;
    RecourseResult locked, open;
};

struct Panel {
    int actor{};
    std::vector<Program> programs;
    Cost cost{};
};

struct Summary {
    int cases{}, paid{}, peak{}, forecasts{}, preparations{}, programs{}, observations{},
        gain{}, gain_at_root{}, changes{}, spent_more{}, spent_less{}, saved_to_send{},
        extra_cost_paid{}, missed{}, executed{}, different{}, opponent_steps{}, before_steps{};
    long long us{};
    std::size_t profiles{};
    comparison::Effects root, option, net;
};

int signal(const View& v) {
    // Deliberately coarse public information. Different jam or demand
    // realizations with the same fleet availability must use one rule.
    int code = 0;
    for (const auto& f : v.market.firms) {
        const int busy = int(std::count_if(f.vans.begin(), f.vans.end(), [](const Van& a) { return a.busy(); }));
        code = code * (fleet + 1) + busy;
    }
    return code;
}

std::vector<Manifest> menu(const Catalog& catalog) {
    auto offers = catalog.reactions();
    check(!offers.empty() && offers.size() <= 2, "continuation width");
    return offers;
}

Panel plan(const Network& g, const View& v, const Policy& p) {
    check(consistent(g, v) && v.market.turn == 2 * days - 3, "bad horizon");
    Panel out;
    out.actor = v.market.actor();
    forward::Model model{g, v, p, out.cost, {}};
    const auto choices = generate(model.prepare(v), out.cost);
    const auto step = [&](const World& w, const Manifest& m) {
        check(out.cost.simulated < limit, "budget");
        return model.transition(w, m);
    };
    for (const auto& offer : choices) {
        if (!model.legal(offer)) continue;
        Program proposal{offer.loads, offer.bill, {}, {}, {}};
        for (Key draw : {1, 2}) {
            const auto launched = step(sample(g, v, draw, false), offer.loads);
            const auto reply = menu(model.prepare(view(g, launched.world))).front();
            const auto after = step(launched.world, reply);
            const auto next = view(g, after.world);
            check(next.market.actor() == out.actor, "authority");
            auto bids = menu(model.prepare(next));
            RecourseRow row{draw, static_cast<Key>(signal(next)), {}};
            for (const auto& bid : bids) {
                const auto end = step(after.world, bid);
                const auto& b = end.world.market;
                check(b.finished() && b.firms[out.actor].profit() * 10 - b.firms[1-out.actor].profit() * 10
                      == end.value && audit(b).empty(), "incorrect settlement");
                row.payoff.push_back(end.value);
            }
            // The backup rank falls back to the first legal bid if only
            // one exists. Keep both rules but charge that order just once.
            if (row.payoff.size() == 1) row.payoff.push_back(row.payoff.front());
            proposal.samples.push_back(std::move(row));
        }
        auto locked = proposal.samples;
        for (auto& row : locked) row.signal = 0;
        proposal.locked = search::recourse(locked, model.risk(), 4);
        proposal.open = search::recourse(proposal.samples, model.risk(), 4);
        check(proposal.open.complete && proposal.locked.complete && proposal.locked.value &&
              proposal.open.value && *proposal.open.value >= *proposal.locked.value, "nested opportunity");
        out.programs.push_back(std::move(proposal));
    }
    check(!out.programs.empty(), "missing first command");
    return out;
}

const Program& winner(const Panel& panel, bool enabled) {
    const Program* best = nullptr;
    auto value = [&](const Program& p) { return *(enabled ? p.open : p.locked).value; };
    for (const auto& p : panel.programs)
        if (!best || value(p) > value(*best) || (value(p) == value(*best) && p.first < best->first)) best = &p;
    return *best;
}

std::size_t rule(const Program& program, int seen, bool enabled) {
    const auto& slots = program.open.signals;
    auto it = std::find(slots.begin(), slots.end(), static_cast<Key>(seen));
    // An unrepresented observation keeps the common prescription; it
    // cannot borrow a result from the most profitable sampled atom.
    if (!enabled || it == slots.end()) return program.locked.winners.front().front();
    const auto& flexible = program.open.winners.front();
    if (*program.locked.value == *program.open.value) return program.locked.winners.front().front();
    return flexible.at(it - slots.begin());
}

void submit_order(const Network& g, World& w, Manifest order) {
    const auto current = view(g, w);
    const int side = current.market.actor();
    const auto invoice = quote(g, current.market, order);
    check(invoice.status == Status::accepted &&
          submit(g, w, {current.key, current.market.turn, side, order}) == Status::accepted &&
          w.market.firms[side].paid == current.market.firms[side].paid + invoice.cost &&
          audit(w.market).empty(), "bad actual order");
}

struct OutcomePair {
    comparison::Result fixed, free;
    Manifest before, after;
    int seen{};
    bool known{};
};

OutcomePair follow(const Network& g, const World& initial, const Program& program, const Policy& p, Summary& t) {
    auto w = initial;
    submit_order(g, w, program.first);
    const auto reply = decide(g, view(g, w), p);
    check(reply.nodes_evaluated <= limit, "rival over budget");
    t.opponent_steps += reply.nodes_evaluated;
    w = comparison::apply(g, w, reply);
    const auto current = view(g, w);
    const int side = current.market.actor();
    check(side == initial.market.actor(), "wrong command window");
    Cost cost{};
    const auto bids = menu(Catalog(g, current, p, cost));
    const int observed = signal(current);
    const auto order = [&](bool enabled) {
        const auto slot = rule(program, observed, enabled);
        return bids.at(slot < bids.size() ? slot : 0);
    };
    const auto settle = [&](Manifest m) {
        auto last = w;
        submit_order(g, last, m);
        check(last.market.finished(), "incomplete execution");
        ++t.executed;
        return comparison::Result{last.market.firms[side], last.market.firms[1-side]};
    };
    const auto a = order(false), b = order(true);
    const auto first = settle(a);
    const auto& slots = program.open.signals;
    const bool known = std::find(slots.begin(), slots.end(), static_cast<Key>(observed)) != slots.end();
    check(known || a == b, "unseen information was used");
    return {first, a == b ? first : settle(b), a, b, observed, known};
}

void run(const Network& g, Key seed, Summary& t, bool details) {
    const Policy p;
    auto w = start(g, seed, int(seed & 1));
    while (w.market.turn < 2 * days - 3) {
        const auto d = decide(g, view(g, w), p);
        check(d.nodes_evaluated <= limit, "early overrun");
        t.before_steps += d.nodes_evaluated;
        w = comparison::apply(g, w, d);
    }
    const auto start_clock = std::chrono::steady_clock::now();
    const auto panel = plan(g, view(g, w), p);
    t.us += std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start_clock).count();
    t.paid += panel.cost.simulated;
    t.peak = std::max(t.peak, panel.cost.simulated);
    t.forecasts += panel.cost.predictions;
    t.preparations += panel.cost.preparations;
    const auto& a = winner(panel, false);
    const auto& b = winner(panel, true);
    const bool change = a.first != b.first;
    for (const auto& q : panel.programs) {
        ++t.programs;
        t.observations += q.open.signals.size() > 1;
        t.gain += *q.open.value > *q.locked.value;
        t.profiles += q.open.evaluated + q.locked.evaluated;
        if (details) {
            std::cout << "P " << t.cases << ' ' << encode(q.first) << ' ' << q.cost;
            for (const auto& row : q.samples)
                std::cout << ' ' << row.signal << ' ' << *row.payoff[0] << ' ' << *row.payoff[1];
            std::cout << ' ' << *q.locked.value << ' ' << *q.open.value << ' ' << q.locked.winners.size()
                      << ' ' << q.open.winners.size() << ' ' << (&q == &a) << ' ' << (&q == &b) << '\n';
        }
    }
    ++t.cases;
    t.gain_at_root += *b.open.value > *a.locked.value;
    t.changes += change;
    t.spent_more += b.cost > a.cost;
    t.spent_less += b.cost < a.cost;
    const auto old = follow(g, w, a, p, t);
    const auto current = change ? follow(g, w, b, p, t) : old;
    t.missed += !current.known;
    if (change) t.root.add(old.fixed, current.fixed);
    if (current.after != current.before) t.option.add(current.fixed, current.free);
    if (change || old.before != current.after) {
        ++t.different;
        t.net.add(old.fixed, current.free);
    }
    const auto saved = b.cost < a.cost;
    const int more = current.free[0].paid - b.cost - (old.fixed[0].paid - a.cost);
    t.saved_to_send += saved && more > 0;
    t.extra_cost_paid += b.cost > a.cost && current.free[0].profit() > old.fixed[0].profit();
    if (details) {
        std::cout << "C " << t.cases-1 << ' ' << panel.cost.simulated << ' ' << current.seen
                  << ' ' << encode(old.before) << ' ' << encode(current.before) << ' ' << encode(current.after);
        for (const auto& f : {old.fixed, current.fixed, current.free})
            for (const auto& side : f)
                std::cout << ' ' << side.profit() << ' ' << side.paid << ' ' << side.served
                          << ' ' << side.late << ' ' << side.beaten;
        std::cout << '\n';
    }
}

} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc != 2 && argc != 3) return 2;
    const auto maps = dispatch::read_networks(argv[1]);
    dispatch::Summary t;
    if (argc == 3 && std::string_view(argv[2]) == "--keys") {
        dispatch::Key key;
        while (std::cin >> key) dispatch::run(maps.at((key >> 16) % maps.size()), key, t, true);
        if (!std::cin.eof() || !t.cases) return 2;
    } else {
        if (argc != 2) return 2;
        for (int k = 0; k < 8; ++k) for (const auto& m : maps) dispatch::run(m, 73020 + k, t, true);
    }
    std::cout << "cases " << t.cases << " paid " << t.paid << " peak " << t.peak << " predictors " << t.forecasts
              << " catalogs " << t.preparations << " profiles " << t.profiles << " programs " << t.programs
              << " observed " << t.observations << " premium " << t.gain << " higher " << t.gain_at_root
              << " changes " << t.changes << " larger " << t.spent_more << " smaller " << t.spent_less
              << " saved_spent " << t.saved_to_send << " paid_gain " << t.extra_cost_paid << " unobserved "
              << t.missed << " ends " << t.executed << " earlier " << t.before_steps << " opponents "
              << t.opponent_steps << " plan_us " << t.us << '\n';
    t.root.print("first");
    t.option.print("exercise");
    t.net.print("total");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
