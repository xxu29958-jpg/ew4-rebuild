#include "catalog.hpp"

#include "adversary.hpp"
#include "assignment.hpp"
#include "bounded_search.hpp"

#include <algorithm>
#include <map>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace dispatch {

// Conditional levels fix the number of vans, the job multiset, then the
// actual assignment to each van. Job identifiers are local to this turn.
static int common_load_prefix(Manifest left, Manifest right) {
    if (left == right) return 3;
    if (std::count(left.begin(), left.end(), -1) != std::count(right.begin(), right.end(), -1))
        return 0;
    std::sort(left.begin(), left.end());
    std::sort(right.begin(), right.end());
    return left == right ? 2 : 1;
}

search::ConditionalPath<3> Decision::conditioned(int slot) const {
    return search::condition<3>(*this, slot, [](const Offer& a, const Offer& b) {
        return common_load_prefix(a.loads, b.loads);
    });
}

bool valid(const Policy& p) {
    return 0 <= p.tail && p.tail <= 80 && 0 <= p.reserve && p.reserve <= 40 &&
           0 <= p.decay && p.decay <= 20 && 0 <= p.contest && p.contest <= 100;
}

std::string profile(const Policy& p) {
    std::ostringstream out;
    out << p.tail << ',' << p.reserve << ',' << p.decay << ',' << p.contest << ',' << p.trained << ',' << p.extra;
    return out.str();
}
Policy parse_profile(std::string_view text) {
    std::istringstream in{std::string(text)};
    Policy p;
    char c{};
    if (!(in >> p.tail >> c >> p.reserve >> c >> p.decay >> c >> p.contest >> c >> p.trained >> c >> p.extra)
        || !valid(p) || profile(p) != text)
        throw std::invalid_argument("invalid policy");
    return p;
}

int encode(const Manifest& loads) {
    int key = 0;
    for (int i : loads) {
        if (i < -1 || i >= days * batch) throw std::invalid_argument("invalid job index");
        key = key * (days * batch + 1) + (i + 1);
    }
    return key;
}

namespace {
struct Branch {
    World world{};
    int value{}, action = -1;
};
struct Model {
    using Key = Manifest;
    using Signature = Manifest;
    using State = World;
    using Response = Branch;
    using Counter = Branch;
    using Screen = int;
    struct Notes {};
    struct Binding { int reply = -1, counter = -1, draw = -1; };

    const Network& g;
    const View& v;
    Policy policy;
    Cost& cost;
    std::map<dispatch::Key, Catalog> contexts;
    const Catalog& prepare(const View& current) {
        auto [it, fresh] = contexts.try_emplace(current.key, g, current, policy, cost);
        if (!fresh) {
            const auto& saved = it->second.observation;
            if (saved.market != current.market || saved.belief != current.belief)
                throw std::logic_error("different view under same identity");
            ++cost.reuses;
        }
        return it->second;
    }

    bool legal(const Offer& o) const {
        return o.feasible && quote(g, v.market, o.loads).status == Status::accepted;
    }
    int common_prefix(const Key& a, const Key& b) const { return common_load_prefix(a, b); }
    Manifest key(const Offer& o) const { return o.loads; }
    Manifest signature(const Offer& o) const { return o.loads; }
    int key(const Branch& b) const { return b.action; }
    int value(const Branch& b) const { return b.value; }
    int close_slot(const std::vector<Offer>&, const std::vector<int>& pool, const std::vector<int>&,
                   std::size_t k) const { return pool.at(k); }
    View observed() const { return v; }
    State draw(const View& source, int i) const {
        return sample(g, source, static_cast<dispatch::Key>(i), i == 0);
    }

    Branch transition(State state, const Manifest& m) {
        const auto active = view(g, state);
        Command c{active.key, active.market.turn, active.market.actor(), m};
        if (submit(g, state, c) != Status::accepted) throw std::logic_error("unexecutable simulated dispatch");
        ++cost.simulated;
        const auto* departures = !state.market.finished() && state.market.turn % 2 && active.market.actor() == v.market.actor()
            ? &prepare(active) : nullptr;
        const int outcome = balance(g, state, v.market.actor(), policy, cost, departures);
        return {std::move(state), outcome, encode(m)};
    }
    std::pair<World, int> play(const State& s, const Offer& o, Notes&) {
        auto step = transition(s, o.loads);
        return {std::move(step.world), step.value};
    }
    int screen(Offer& o) {
        auto step = transition(draw(v, 0), o.loads);
        o.total_score = o.base_score = step.value;
        return step.value;
    }
    void deepen(int, int&, Screen&, Offer&) const { throw std::logic_error("unsupported non-tree profile"); }

    std::vector<Branch> branches(const State& s, int cap, int& cursor, bool* truncated) {
        std::vector<Branch> out;
        if (s.market.finished()) return out;
        if (cursor >= cap) {
            if (truncated) *truncated = true;
            return out;
        }
        const auto& book = prepare(view(g, s));
        for (const auto& m : book.reactions()) {
            if (!search::charge_node(cursor, cap, truncated)) break;
            out.push_back(transition(s, m));
        }
        return out;
    }
    std::vector<Response> responses(const State& s, int, int cap, int& cursor, bool* truncated) {
        return branches(s, cap, cursor, truncated);
    }
    std::vector<Counter> counters(const Response& r, int cap, int& cursor) {
        return branches(r.world, cap, cursor, nullptr);
    }
    Counter best(const Response& r, int cap, int& cursor, bool* truncated) {
        auto list = branches(r.world, cap, cursor, truncated);
        if (list.empty()) return Counter{r.world, r.value, -1};
        auto winner = std::max_element(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return a.value < b.value || (a.value == b.value && a.action > b.action);
        });
        return std::move(*winner);
    }
    std::vector<Response> follow(const Counter& c, int cap, int& cursor, bool* truncated) {
        return branches(c.world, cap, cursor, truncated);
    }
    search::RiskAdjustment risk() const { return {policy.tail / 100., 0, 0, 0}; }
    search::RiskScore score(const Offer&, std::vector<int> values) const {
        return search::summarize_risk(std::move(values), risk());
    }
    void rank(Offer& o) const { o.total_score = risk()(o.expected_belief_score, o.worst_belief_score); }
    void begin(Offer&) const {}
    void screened(Offer&) const {}
    void bind(Offer&, int, const Response& r, const Counter& c, int i, Binding& b) const {
        b = {r.action, c.action, i};
    }
    void note_reply(Offer&, const Response&, const Counter&) const {}
    void uncontested(Offer&) const {}
    Notes notes(Screen) const { return {}; }
    void finish(Offer& o, Notes, Binding b, bool) const {
        o.reply = b.reply;
        o.counter = b.counter;
        o.draw = b.draw;
    }
    void finish_screen(Offer& o, Screen screen_value) const {
        o.expected_belief_score = o.worst_belief_score = o.total_score = screen_value;
    }
};

template<class Result = Decision>
Result solve(const Network& g, const View& v, const Policy& p, const std::vector<Manifest>* external) {
    if (!consistent(g, v)) throw std::invalid_argument("stale decision view");
    if (!valid(p) || v.market.finished()) throw std::invalid_argument("inactive dispatch");
    Result d;
    d.observation = v.key;
    d.turn = v.market.turn;
    d.side = v.market.actor();
    Model model{g, v, p, d.cost, {}};
    const auto& root = model.prepare(v);
    if (external) {
        if (external->empty() || external->size() > ordinary_width + 1)
            throw std::invalid_argument("external offer count");
        std::map<Manifest, std::size_t> slots;
        for (auto loads : *external) {
            auto o = proposal(root, loads, false);
            d.cost.rejections += !o.feasible;
            search::insert_unique(d.candidates, slots, std::move(o), [](const Offer& item) { return item.loads; });
        }
    } else {
        d.candidates = generate(root, d.cost);
    }
    search::Limits cfg{limit, replies, ordinary_width, 0, 25, 0, false, true, false, false};
    search::schedule_portfolio(cfg, d.candidates, [&](std::size_t, const Offer& o) {
        if (!model.legal(o)) return search::Role::excluded;
        return o.extra ? search::Role::optional : search::Role::ordinary;
    });
    search::run(model, cfg, d.candidates.size(), d);
    if (d.chosen_candidate_id < 0) throw std::invalid_argument("no executable offer");
    reconcile(d);
    return d;
}
} // namespace

Decision decide(const Network& g, const View& v, const Policy& p) { return solve(g, v, p, nullptr); }
AuditedDecision inspect_decision(const Network& g, const View& v, const Policy& p) {
    return solve<AuditedDecision>(g, v, p, nullptr);
}
Decision compare(const Network& g, const View& v, const Policy& p, const std::vector<Manifest>& external) {
    return solve(g, v, p, &external);
}

void reconcile(const Decision& d) {
    const auto fail = [](const char* s) { throw std::logic_error(s); };
    int cursor = 0;
    std::vector<int> total(d.candidates.size());
    for (auto& trial : d.trials) {
        if (trial.before != cursor || trial.after < trial.before || trial.after > trial.limit || trial.limit > limit)
            fail("bad trial ledger");
        total.at(trial.candidate) += trial.after - trial.before;
        cursor = trial.after;
    }
    if (cursor != d.nodes_evaluated || cursor != d.cost.simulated || cursor < 1 || cursor > limit ||
        cursor != d.screen_nodes_spent + d.contender_nodes_spent + d.final_nodes_spent) fail("bad node ledger");
    for (std::size_t i = 0; i < total.size(); ++i) {
        const auto& o = d.candidates[i];
        if (total[i] != o.nodes_evaluated || (total[i] && !o.feasible)) fail("bad offer ledger");
    }
    if (!d.winner().feasible || !d.winner().nodes_evaluated) fail("winner was not evaluated");
    for (auto& p : d.panels) {
        auto full = std::count_if(d.trials.begin(), d.trials.end(), [&](const auto& t) {
            return t.phase == p.phase && t.draw == p.draw && t.complete;
        });
        if ((full == p.size) != p.complete) fail("unreconciled panel");
    }
}
} // namespace dispatch
