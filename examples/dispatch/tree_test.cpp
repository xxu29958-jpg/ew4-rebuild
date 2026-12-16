// The two firms have separate vehicles. Only the first order of a day
// can reuse a local booking. Day-end departures remain joint transitions.
#include "comparison_test.hpp"
#include "forward.hpp"

#include <map>
#include <string_view>

namespace dispatch {
namespace {
using comparison::check;
using comparison::apply;
using comparison::finish;
using comparison::Effects;
using comparison::Result;
using forward::Branch;

struct Facts {
    int shifts{}, trees{}, paired{}, active{}, reads{}, trial_reads{}, steps{}, joint{}, changed_state{},
        checked{}, spent{}, votes{}, last{}, confirmed{}, saved{}, failed{}, checks_floor{}, saved_credit{};
    Effects repeat, credit;
};

struct Trace : Decision {
    using Decision::record;
    std::vector<search::TreeVisit> path;
    void record(const search::TreeVisit& visit) { path.push_back(visit); }
};

struct Sighting {
    World before;
    Manifest loads;
    Branch actual;
};

struct Service : forward::Model {
    Facts& facts;
    std::vector<Sighting>& checks;
    bool bounded;
    bool sharing;

    bool tree_payments_only() const { return true; }
    int minimum_visit_cost(const View& current, bool deep) const {
        if (!bounded) return 0;
        ++facts.checks_floor;
        // There is at least an idle offer until the end of the market.
        // The first reaction alone might already be paid on this draw.
        const int n = std::clamp(2 * days - current.market.turn, 0, deep ? 4 : 3);
        return n - (n > 1 && sharing && current.market.turn % 2 ? 1 : 0);
    }

    struct Pair {
        search::ReuseCost& charge;
        const Market* first = nullptr;
        std::map<Manifest, Firm> departures;
        bool receiving = false;

        auto responses(search::IndependentReplies&, Service& m, const State& state, int,
                       int cap, int& cursor, bool* cut) {
            const auto& b = state.market;
            if (b.finished() || b.turn % 2) {
                if (!b.finished()) ++m.facts.joint;
                return m.branches(state, cap, cursor, cut);
            }
            std::vector<Branch> out;
            const auto current = view(m.g, state);
            const auto& book = m.prepare(current);
            const int actor = b.actor();
            bool equivalent = false;
            if (!receiving) {
                first = &b;
            } else if (first) {
                // Compare the entire market except the untouched firm.
                auto local = *first;
                local.firms[1 - actor] = b.firms[1 - actor];
                equivalent = local == b;
                m.facts.changed_state += !equivalent;
            }
            for (const auto& loads : book.reactions()) {
                const auto found = departures.find(loads);
                if (equivalent && found != departures.end() && charge.reuse(cursor, cap)) {
                    check(quote(m.g, b, loads).status == Status::accepted, "unauthorized reuse");
                    auto next = state;
                    next.market.firms[actor] = found->second;
                    ++next.market.turn;
                    auto result = m.assess(std::move(next), loads, current);
                    m.checks.push_back({state, loads, result});
                    out.push_back(std::move(result));
                    continue;
                }
                if (!search::charge_node(cursor, cap, cut)) break;
                out.push_back(m.transition(state, loads));
                if (!receiving) departures.emplace(loads, out.back().world.market.firms[actor]);
            }
            return out;
        }
        void finish(bool complete) {
            receiving = true;
            if (!complete) first = nullptr;
        }
    };
    Pair tree_round(search::ReuseCost& charge) const { return {charge, nullptr, {}, false}; }
    auto counters(const Response& r, int cap, int& cursor, bool* cut = nullptr) {
        return branches(r.world, cap, cursor, cut);
    }
};

Trace evaluate(const Network& g, const View& v, Policy p, Facts& facts, bool shared, bool one, bool floor = false) {
    Trace d;
    d.observation = v.key;
    d.turn = v.market.turn;
    d.side = v.market.actor();
    std::vector<Sighting> checks;
    Service model{{g, v, p, d.cost, {}}, facts, checks, floor, shared};
    d.candidates = generate(model.prepare(v), d.cost);
    search::Limits cfg{limit, replies, ordinary_width, 0, 25, 0, false, true, false, false};
    cfg.share_tree_steps = shared;
    cfg.last_tree_opening = one;
    search::schedule_portfolio(cfg, d.candidates, [&](std::size_t, const Offer& o) {
        if (!model.legal(o)) return search::Role::excluded;
        return o.extra ? search::Role::optional : search::Role::ordinary;
    });
    search::run(model, cfg, d.candidates.size(), d);
    reconcile(d);
    int reads = 0;
    for (const auto& v0 : d.path) reads += v0.attempt.reused_steps;
    check(reads == static_cast<int>(checks.size()), "duplicate read");
    facts.reads += reads;
    // Independent reference replay outside the planner. No observations
    // from this check can enter its quota, catalog, or random stream.
    Cost reference{};
    forward::Model other{g, v, p, reference, {}};
    for (const auto& [before, loads, actual] : checks) {
        const auto expected = other.transition(before, loads);
        const auto& a = actual.world;
        const auto& b = expected.world;
        check(a.market == b.market && a.beliefs == b.beliefs && a.jam == b.jam &&
              a.traffic.state == b.traffic.state && a.demand.state == b.demand.state &&
              expected.action == actual.action && expected.value == actual.value, "wrong transition");
    }
    check(reference.simulated == reads, "wrong reference budget");
    facts.checked += reference.simulated;
    return d;
}

int prefix(const Decision& a, const Trace& b) {
    check(a.observation == b.observation && a.candidates.size() == b.candidates.size() &&
          a.adjudication_mode == b.adjudication_mode && b.trials.size() >= a.trials.size(), "scope changed");
    int extra = 0;
    for (std::size_t i = 0; i < b.trials.size(); ++i) {
        const auto& y = b.trials[i];
        if (i >= a.trials.size()) {
            extra += y.complete;
            continue;
        }
        const auto& x = a.trials[i];
        check(x.phase == y.phase && x.candidate == y.candidate && x.draw == y.draw &&
              x.value == y.value && x.complete == y.complete, "displaced vote");
    }
    for (std::size_t i = 0; i < a.candidates.size(); ++i) {
        auto x = a.candidates[i];
        const auto& y = b.candidates[i];
        check(x.loads == y.loads && x.feasible == y.feasible && x.extra == y.extra &&
              x.effective_visits <= y.effective_visits && x.search_horizon <= y.search_horizon, "lost contract");
        x.nodes_evaluated = y.nodes_evaluated;
        if (!extra) check(x == y, "advice changed without support");
    }
    if (!extra) check(a.order() == b.order(), "unexplained switch");
    return extra;
}

int guarded(const Trace& active, const Trace& bounded) {
    check(active.order() == bounded.order() && active.candidates.size() == bounded.candidates.size() &&
          active.path.size() >= bounded.path.size() && active.path.size() <= bounded.path.size() + 1 &&
          active.nodes_evaluated >= bounded.nodes_evaluated, "telemetry changed by cost bound");
    for (std::size_t i = 0; i < bounded.path.size(); ++i) {
        const auto& x = active.path[i];
        const auto& y = bounded.path[i];
        check(x.attempt.candidate == y.attempt.candidate && x.attempt.draw == y.attempt.draw &&
              x.attempt.value == y.attempt.value && x.attempt.complete == y.attempt.complete &&
              x.keys == y.keys && x.choices == y.choices && x.spent == y.spent, "bound changed visit");
    }
    if (active.path.size() > bounded.path.size())
        check(active.path.back().pending_layer != 0 && !active.path.back().attempt.complete,
              "bound excluded valid vote");
    for (std::size_t i = 0; i < active.candidates.size(); ++i) {
        auto x = active.candidates[i];
        x.nodes_evaluated = bounded.candidates[i].nodes_evaluated;
        check(x == bounded.candidates[i], "bound changed proposal");
    }
    return active.nodes_evaluated - bounded.nodes_evaluated;
}

void run_sheet(const Network& g, Key key, Facts& t) {
    const Policy p;
    auto w = start(g, key, int(key & 1));
    while (!w.market.finished()) {
        const auto v = view(g, w);
        const auto a = decide(g, v, p);
        ++t.shifts;
        if (a.adjudication_mode != "ismcts_ucb") {
            w = apply(g, w, a);
            continue;
        }
        ++t.trees;
        std::map<Manifest, Result> futures;
        auto compare = [&](const Decision& x, const Decision& y, Effects& e) {
            if (x.order() == y.order()) return;
            auto observe = [&](const Decision& d) -> const Result& {
                auto [it, fresh] = futures.try_emplace(d.winner().loads);
                if (fresh) it->second = finish(g, w, d, p);
                return it->second;
            };
            e.add(observe(x), observe(y));
        };
        if (std::any_of(a.candidates.begin(), a.candidates.end(), [](const Offer& o) { return o.extra; })) {
            ++t.paired;
            const int before = t.reads;
            const auto b = evaluate(g, v, p, t, true, false);
            t.active += t.reads > before;
            t.trial_reads += t.reads - before;
            t.steps += static_cast<int>(b.trials.size() - a.trials.size());
            t.spent += b.nodes_evaluated - a.nodes_evaluated;
            t.votes += prefix(a, b);
            compare(a, b, t.repeat);
            if (b.path.back().pending_layer)
                t.saved += guarded(b, evaluate(g, v, p, t, true, false, true));
        }
        if (a.nodes_evaluated == limit - 1) {
            ++t.last;
            const auto c = evaluate(g, v, p, t, false, true);
            const int add = prefix(a, c);
            check(c.nodes_evaluated == limit && c.trials.size() == a.trials.size() + 1, "one-credit trial");
            const bool can_finish = a.turn + 1 == 2 * days;
            check(bool(add) == can_finish, "mandatory following offer");
            t.confirmed += add;
            t.failed += !add;
            compare(a, c, t.credit);
            t.saved_credit += guarded(c, evaluate(g, v, p, t, false, true, true));
        }
        w = apply(g, w, a);
    }
}

} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3) return 2;
    const auto maps = dispatch::read_networks(argv[1]);
    dispatch::Facts t;
    if (argc == 3 && std::string_view(argv[2]) == "--keys") {
        dispatch::Key key;
        while (std::cin >> key) for (const auto& g : maps) dispatch::run_sheet(g, key, t);
        if (!std::cin.eof() || !t.shifts) return 2;
    } else {
        if (argc != 2) return 2;
        for (int i = 0; i < 8; ++i) for (const auto& g : maps) dispatch::run_sheet(g, 31000 + i, t);
    }
    std::cout << "shifts " << t.shifts << " trees " << t.trees << " paired " << t.paired
              << " active " << t.active << " reads " << t.trial_reads << " including_controls " << t.reads
              << " checks " << t.checked
              << " joint " << t.joint << " mismatched " << t.changed_state
              << " attempts " << t.steps << " votes " << t.votes << " paid_delta " << t.spent
              << " floors " << t.checks_floor << " saved " << t.saved << " last_saved " << t.saved_credit
              << " last " << t.last << " confirmed " << t.confirmed << " failed " << t.failed << '\n';
    t.repeat.print("repeat");
    t.credit.print("credit");
    if (argc == 2 && !(t.active && t.confirmed && t.failed && t.saved && t.saved_credit && t.checked == t.reads))
        return 1;
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
