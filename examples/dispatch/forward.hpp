#pragma once

#include "catalog.hpp"
#include "adversary.hpp"
#include "bounded_search.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

// The transport forecast is local to one view and policy. A caller that
// models separate contracts can reuse this adapter, including its reactions.
namespace dispatch::forward {

// Conditional levels fix the number of vans, the job multiset, then the
// actual assignment to each van. Job identifiers are local to this turn.
inline int common_load_prefix(Manifest left, Manifest right) {
    if (left == right) return 3;
    if (std::count(left.begin(), left.end(), -1) != std::count(right.begin(), right.end(), -1))
        return 0;
    std::sort(left.begin(), left.end());
    std::sort(right.begin(), right.end());
    return left == right ? 2 : 1;
}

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
        return assess(std::move(state), m, active);
    }
    Branch assess(State state, const Manifest& m, const View& active) {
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

    // A completed market needs no reply. Otherwise the catalog always
    // contains at least the idle offer. Branches bill each transition
    // or mark the query incomplete, including exactly at the cap.
    bool resolves_at_limit() const { return true; }
    int minimum_panel_cost(const State& s, int distinct) const {
        // Each action consumes one shift. Fresh finalists have no
        // prepaid successors and the forecast ends after four shifts.
        return distinct * std::clamp(2 * days - s.market.turn, 0, 4);
    }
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

} // namespace dispatch::forward
