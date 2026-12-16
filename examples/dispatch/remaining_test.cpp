// Paid transitions and no-cost queries on actual Relay decisions. Keep
// each decision's visible state and complete manifest list fixed.
#include "forward.hpp"

#include <array>
#include <map>
#include <string_view>
#include <iostream>
#include <tuple>
#include <type_traits>

namespace dispatch {
namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::logic_error(message);
}

// The rule's observation and sampled state deliberately differ.
static_assert(!std::is_same_v<decltype(std::declval<forward::Model>().observed()), World>);

struct Mode : forward::Model {
    bool exact, use_floor;
    int& inquiries;

    bool resolves_at_limit() const { return exact && forward::Model::resolves_at_limit(); }
    int minimum_panel_cost(const State& s, int count) const {
        if (!use_floor) return 0;
        ++inquiries;
        return forward::Model::minimum_panel_cost(s, count);
    }
};

Decision extend(const Network& g, const View& v, Policy p, bool exact, bool floor, int& checks) {
    Decision d;
    d.observation = v.key;
    d.turn = v.market.turn;
    d.side = v.market.actor();
    Mode model{{g, v, p, d.cost, {}}, exact, floor, checks};
    d.candidates = generate(model.prepare(v), d.cost);
    search::Limits cfg{limit, replies, ordinary_width, 0, 25, 0, false, true, false, false};
    cfg.extend_final_draws = true;
    search::schedule_portfolio(cfg, d.candidates, [&](std::size_t, const Offer& o) {
        if (!model.legal(o)) return search::Role::excluded;
        return o.extra ? search::Role::optional : search::Role::ordinary;
    });
    search::run(model, cfg, d.candidates.size(), d);
    reconcile(d);
    return d;
}

int draws(const Decision& d) {
    return d.adjudication_mode == "staged_shared_panel_ply4" ? d.adjudication_panel_draws : 0;
}

auto credited(const Decision& d) {
    using Row = std::tuple<int, int, int, int, int, int, int, bool>;
    std::vector<Row> out;
    for (const auto& t : d.trials) {
        if (draws(d) && t.phase == search::Phase::final_panel && t.draw >= draws(d)) continue;
        out.emplace_back(int(t.phase), t.candidate, t.draw, t.before, t.after, t.reused_depth, t.value, t.complete);
    }
    return out;
}

void prefix(const Decision& a, const Decision& b) {
    check(a.observation == b.observation && a.candidates.size() == b.candidates.size() &&
          a.adjudication_mode == b.adjudication_mode && draws(a) <= draws(b), "scope drift");
    for (std::size_t i = 0; i < a.candidates.size(); ++i) {
        const auto& l = a.candidates[i];
        const auto& r = b.candidates[i];
        check(l.loads == r.loads && l.extra == r.extra && l.feasible == r.feasible &&
              l.allocator_stage_reached == r.allocator_stage_reached && l.search_horizon == r.search_horizon &&
              l.effective_visits <= r.effective_visits, "lost legal load or opportunity");
        if (draws(a) == draws(b))
            check(l.expected_belief_score == r.expected_belief_score && l.worst_belief_score == r.worst_belief_score &&
                  l.total_score == r.total_score && l.draw == r.draw && l.reply == r.reply && l.counter == r.counter,
                  "failed round changed advice");
    }
    const auto x = credited(a), y = credited(b);
    check(x.size() <= y.size() && std::equal(x.begin(), x.end(), y.begin()), "changed decision history");
    if (draws(a) == draws(b)) check(a.order() == b.order(), "unexplained switch");
}

World apply(const Network& g, World w, const Decision& d) {
    const auto paid = w.market.firms[d.side].paid;
    check(submit(g, w, d.order()) == Status::accepted && w.market.firms[d.side].paid == paid + d.winner().bill &&
          audit(w.market).empty(), "illegal or unbalanced dispatch");
    return w;
}

// Apply the changed order once. Both continuations then use the original
// policy and stop at the actual end of this market.
using Result = std::array<Firm, 2>;
Result finish(const Network& g, World w, const Decision& choice, Policy policy) {
    w = apply(g, w, choice);
    while (!w.market.finished()) {
        const auto d = decide(g, view(g, w), policy);
        w = apply(g, w, d);
    }
    return {w.market.firms[choice.side], w.market.firms[1 - choice.side]};
}

struct Effects {
    int changed{}, gains{}, losses{};
    std::array<int, 2> net{}, served{}, late{}, beaten{};
    void add(const Result& prior, const Result& next) {
        ++changed;
        int diff = 0;
        for (int i = 0; i < 2; ++i) {
            const int profit = next[i].profit() - prior[i].profit();
            diff += i ? -profit : profit;
            net[i] += profit;
            served[i] += next[i].served - prior[i].served;
            late[i] += next[i].late - prior[i].late;
            beaten[i] += next[i].beaten - prior[i].beaten;
        }
        gains += diff > 0;
        losses += diff < 0;
    }
    void print(const char* name) const {
        std::cout << name << " switches " << changed << " gains " << gains << " losses " << losses;
        for (int i = 0; i < 2; ++i)
            std::cout << (i ? " other " : " chooser ") << net[i] << ' ' << served[i] << ' '
                      << late[i] << ' ' << beaten[i];
        std::cout << '\n';
    }
};

struct Totals {
    int cases{}, active{}, queries{}, savings{}, last{}, new_draws{}, touched{}, exact_spend{};
    Effects tail, credit, total;
    std::array<int, 4> nodes{}, shared{};
};

void exercise(const Network& g, Key key, Totals& t) {
    auto w = start(g, key, int(key & 1));
    const Policy policy;
    while (!w.market.finished()) {
        const auto v = view(g, w);
        const auto a = decide(g, v, policy);
        ++t.cases;
        if (!draws(a)) {
            w = apply(g, w, a);
            continue;
        }
        ++t.active;
        const auto b = extend(g, v, policy, false, false, t.queries);
        const auto c = extend(g, v, policy, true, false, t.queries);
        const auto d = extend(g, v, policy, true, true, t.queries);
        prefix(a, b);
        prefix(b, c);
        prefix(c, d);
        check(draws(c) == draws(d) && c.nodes_evaluated >= d.nodes_evaluated, "bad lower bound");
        int i = 0;
        for (auto arm : {&a, &b, &c, &d}) {
            t.nodes[i] += arm->nodes_evaluated;
            t.shared[i++] += draws(*arm);
        }
        t.savings += c.nodes_evaluated - d.nodes_evaluated;
        t.new_draws += draws(b) > draws(a);
        t.touched += c.nodes_evaluated > b.nodes_evaluated;
        t.exact_spend += c.nodes_evaluated > b.nodes_evaluated && draws(c) > draws(b);
        if (draws(c) > draws(b)) {
            ++t.last;
            check(c.nodes_evaluated == c.trials.back().limit, "not a binding credit");
        }
        // Different observations or input histories can never share a
        // continuation. Key only the submitted command on this fixed turn.
        std::map<Manifest, Result> outcomes;
        auto settle = [&](const Decision& pick) -> const Result& {
            auto [it, first] = outcomes.try_emplace(pick.winner().loads);
            if (first) it->second = finish(g, w, pick, policy);
            return it->second;
        };
        auto measure = [&](Effects& e, const Decision& left, const Decision& right) {
            if (left.order() != right.order()) e.add(settle(left), settle(right));
        };
        measure(t.tail, a, b);
        measure(t.credit, b, c);
        measure(t.total, a, d);
        w = apply(g, w, a);
    }
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3) return 2;
    const auto maps = dispatch::read_networks(argv[1]);
    dispatch::Totals t;
    const bool supplied = argc == 3 && std::string_view(argv[2]) == "--keys";
    if (supplied) {
        dispatch::Key key;
        while (std::cin >> key) for (const auto& g : maps) dispatch::exercise(g, key, t);
        if (!std::cin.eof() || !t.cases) return 2;
    } else {
        if (argc == 3) return 2;
        for (int i = 0; i < 4; ++i) for (const auto& g : maps) dispatch::exercise(g, 23000 + i, t);
    }
    std::cout << "shifts " << t.cases << " staged " << t.active << " bounds " << t.queries
              << " saved " << t.savings << " more " << t.new_draws << " credit " << t.last
              << " paid_more " << t.touched << " used_more " << t.exact_spend << '\n';
    t.tail.print("suffix");
    t.credit.print("credit");
    t.total.print("both");
    for (int i = 0; i < 4; ++i)
        std::cout << i << '\t' << t.nodes[i] << '\t' << t.shared[i] << '\n';
    if (!supplied && (!t.queries || !t.active || !t.savings)) return 1;
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}