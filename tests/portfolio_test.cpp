// Controlled waiting-time curves isolate scheduler effects. No game data.
#include "adversary.hpp"
#include "bounded_search.hpp"

#include <array>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <tuple>

namespace {
using namespace ew4::search;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Job : Assessment {
    int id, benefit;
    Role role;
    Job(int key, int reward, Role type = Role::ordinary) : id(key), benefit(reward), role(type) {}
};

struct Report : SearchRecord<Job> {
    std::vector<Trial> trials;
    std::vector<TreeVisit> paths;
    void record(const TreeVisit& visit) { paths.push_back(visit); }
    std::vector<Panel> panels;
    void record(Trial trial) { trials.push_back(trial); }
    void record(Panel panel) { panels.push_back(panel); }
    int winner() const { return candidates.at(chosen_candidate_id).id; }
    const Job& find(int id) const {
        for (const auto& job : candidates) if (job.id == id) return job;
        throw std::logic_error("missing job");
    }
};

enum class Load { boundary, partial, narrow, aligned, costless, shuffled };

struct Network {
    Load load;
    using Key = int;
    using Signature = int;
    using Screen = int;
    using Notes = int;
    using Binding = int;
    struct State { int draw, job; };
    struct Response { State state; int score, route; };
    struct Counter { State state; int score, route; };
    bool legal(const Job& j) const { return j.role != Role::excluded; }
    int key(const Job& j) const { return j.id; }
    int signature(const Job& j) const { return j.id; }
    int key(Response r) const { return r.route; }
    int key(Counter c) const { return c.route; }
    int value(Response r) const { return r.score; }
    int value(Counter c) const { return c.score; }
    int close_slot(const std::vector<Job>&, const std::vector<int>& pool, const std::vector<int>&,
                   std::size_t k) const { return pool.at(k); }
    State observed() const { return {0, -1}; }
    State draw(State, int i) const { return {i, -1}; }
    std::pair<State, int> play(State s, const Job& j, Notes&) const {
        require(legal(j), "ineligible job was simulated");
        s.job = j.id;
        return {s, j.benefit};
    }
    Screen screen(Job& j) const { return j.base_score = j.total_score = j.benefit; }
    void deepen(int, int&, Screen&, Job&) const { throw std::logic_error("unexpected branch"); }

    // Each outbound route, rerouting choice and follow-up costs one node.
    // Delay on job 1 first appears on draw 2. The optional bid has one
    // competing route on draw 0 and no way to recover the delay.
    int routes(State s) const {
        if (load == Load::costless) return 0;
        if (load == Load::narrow || load == Load::aligned) return 4;
        if (load == Load::shuffled) return 1 + (s.draw * 7 + s.job * 11) % 4;
        if (s.job == 9) return 1;
        return (s.draw == 0 && s.job == 6) || (s.draw == 2 && load == Load::boundary) ? 3 : 4;
    }
    int diversions(State s) const {
        if (load == Load::narrow) return 4;
        if (load == Load::aligned) return 2;
        if (load == Load::shuffled) return (s.draw * 3 + s.job * 13) % 5;
        return s.job == 9 ? 0 : 2;
    }
    std::vector<Response> responses(State s, int base, int cap, int& cursor, bool* trunc) const {
        std::vector<Response> out;
        const int sensitive = load == Load::aligned ? 2 : 1;
        const int delay = (s.job == 0 || s.job == 9) ? 42 : s.job == sensitive && s.draw == 2 ? 60 : 0;
        for (int i = 0; i < routes(s) && charge_node(cursor, cap, trunc); ++i)
            out.push_back({s, base - std::max(0, delay - i), i});
        return out;
    }
    // Staying on the current course is a free baseline. Extra routes
    // carry a detour surcharge, so they do not change the required wait.
    std::vector<Counter> options(Response r, int cap, int& cursor, bool* trunc) const {
        std::vector<Counter> out{{r.state, r.score, 0}};
        for (int i = 1; i <= diversions(r.state) && charge_node(cursor, cap, trunc); ++i)
            out.push_back({r.state, r.score - i, i});
        return out;
    }
    std::vector<Counter> counters(Response r, int cap, int& cursor) const {
        return options(r, cap, cursor, nullptr);
    }
    Counter best(Response r, int cap, int& cursor, bool* trunc) const {
        const auto out = options(r, cap, cursor, trunc);
        return *std::max_element(out.begin(), out.end(), [](auto a, auto b) { return a.score < b.score; });
    }
    std::vector<Response> follow(Counter c, int cap, int& cursor, bool* trunc) const {
        std::vector<Response> out;
        for (int i = 0; i < routes(c.state) && charge_node(cursor, cap, trunc); ++i)
            out.push_back({c.state, c.score + i, i});
        return out;
    }
    static constexpr RiskAdjustment risk{.25, 0, 0, 0};
    RiskScore score(const Job&, std::vector<int> vals) const { return summarize_risk(std::move(vals), risk); }
    void rank(Job& j) const { j.total_score = risk(j.expected_belief_score, j.worst_belief_score); }
    void begin(Job&) const {}
    void screened(Job&) const {}
    void bind(Job&, int, Response, Counter, int, Binding&) const {}
    void note_reply(Job&, Response, Counter) const {}
    void uncontested(Job&) const {}
    int notes(Screen) const { return 0; }
    void finish(Job&, Notes, Binding, bool) const {}
    void finish_screen(Job&, Screen) const {}
};

void reconcile(const Report& report, int cap) {
    int cursor = 0;
    std::size_t seen = 0;
    std::vector<int> costs(report.candidates.size());
    for (const auto& t : report.trials) {
        require(t.before == cursor && t.before <= t.after && t.after <= t.limit && t.limit <= cap, "cursor");
        if (t.phase == Phase::tree) {
            const auto& v = report.paths.at(seen++);
            const auto& a = v.attempt;
            require(a.draw == t.draw && a.candidate == t.candidate && a.complete == t.complete &&
                    a.value == t.value && a.before == cursor && a.after == t.after && a.limit == t.limit,
                    "attempt identity");
            require(std::accumulate(v.spent.begin(), v.spent.end(), 1) == a.after - cursor, "path cost");
            require(v.depth >= 1 && v.depth <= 4, "path depth");
            for (int j = 0; j < 3; ++j) {
                require(v.spent[j] >= 0 && (v.choices[j] > 0) == (j + 1 < v.depth), "reply count");
                if (j + 1 >= v.depth) require(!v.keys[j], "key past leaf");
            }
        }
        costs.at(t.candidate) += t.after - t.before;
        cursor = t.after;
    }
    require(seen == report.paths.size(), "extra tree path");
    require(cursor == report.nodes_evaluated, "trial sum");
    require(cursor == report.screen_nodes_spent + report.contender_nodes_spent + report.final_nodes_spent,
            "stage sum");
    for (std::size_t i = 0; i < costs.size(); ++i)
        require(costs[i] == report.candidates[i].nodes_evaluated, "candidate sum");
    for (auto p : report.panels) {
        const int complete = static_cast<int>(std::count_if(report.trials.begin(), report.trials.end(),
            [&](auto t) { return t.phase == p.phase && t.draw == p.draw && t.complete; }));
        require(p.complete == (complete == p.size), "incomplete panel");
    }
}


constexpr int top_value = std::numeric_limits<int>::max();
constexpr int low_value = std::numeric_limits<int>::lowest();
// At full credit a legal reply still needs an actor. A final reversal
// can span more than INT_MAX even when the reduced score is exactly zero.
struct QuoteRange : Network {
    int final_price;
    std::array<int, 3> actor{};
    std::array<int, 3> bound{};
    std::vector<Response> responses(State s, int base, int cap, int& cursor, bool* cut) const {
        if (charge_node(cursor, cap, cut)) return {{s, base, s.job + 10}};
        return {};
    }
    Counter best(Response r, int, int&, bool*) const {
        return {r.state, r.state.job == 1 ? top_value : r.score, r.route + 10};
    }
    std::vector<Counter> counters(Response r, int cap, int& cursor) const {
        return {best(r, cap, cursor, nullptr)};
    }
    std::vector<Response> follow(Counter c, int cap, int& cursor, bool* cut) const {
        if (charge_node(cursor, cap, cut))
            return {{c.state, c.state.job == 1 ? final_price : c.score, c.route + 10}};
        return {};
    }
    void bind(Job& j, int, Response r, Counter c, int, Binding& target) {
        require(r.state.job == j.id && c.route == 20 + j.id, "wrong binding source");
        target = c.route;
        ++bound[j.id];
    }
    void finish(Job& j, Notes, Binding chosen, bool) {
        actor[j.id] = chosen;
    }
};

void extreme_quotes() {
    for (bool panel : {false, true}) {
        for (int value : {top_value, low_value}) {
            QuoteRange model{{Load::costless}, value};
            Report report;
            report.candidates = {Job(1, top_value), Job(2, 100)};
            Limits limits{96, 4, 2, 0, 25, 0, false, true, panel, false};
            limits.reject_unresolved = true;
            run(model, limits, 2, report);
            reconcile(report, 96);
            const bool full_price = value == top_value;
            const int expected = full_price ? top_value : 0;
            const auto& job = report.find(1);
            require(job.search_horizon == 4 && job.expected_belief_score == expected &&
                    job.worst_belief_score == expected && job.total_score == expected, "extreme return");
            require(report.winner() == (full_price ? 1 : 2), "overflow reversed the decision");
            require(model.actor[1] == 21 && model.actor[2] == 22, "maximum score lost the reply binding");
            require(model.bound[1] == 1 + (panel && !full_price) && model.bound[2] == 1,
                    "missing or repeated binding on a tie");
        }
    }
    require(followup_score(low_value, top_value, low_value) == low_value, "unrepresentable final loss");
    require(followup_score(-4, top_value, top_value - 3) == -5, "odd losses truncate toward zero");
    require(followup_score(13, low_value, top_value) == 13, "positive follow-up penalized");
}

Report solve(Load load, int width, int prefix, int optional, int position, int cap = 96, int reverse = 0,
             bool finish_started = false) {
    Network model{load};
    Limits limits{cap, 4, 8, 0, 25, 0, false, true, false, false};
    limits.finish_started = finish_started;
    Report r;
    for (int i = 1; i <= width; ++i) {
        const int benefit = i == 1 ? 120 : i == 2 ? (load == Load::aligned ? 122 : 118) : i <= 6 ? 70 - i : 9 - i;
        r.candidates.emplace_back(i, benefit);
    }
    if (optional) {
        r.candidates.insert(r.candidates.begin() + position, Job(optional < 0 ? 0 : 9, std::abs(optional), Role::optional));
        ++prefix;
    }
    const auto split = r.candidates.begin() + prefix;
    if (reverse & 1) std::reverse(r.candidates.begin(), split);
    if (reverse & 2) std::reverse(split, r.candidates.end());
    r.candidates.emplace_back(10, 9000, Role::excluded);
    schedule_portfolio(limits, r.candidates, [](std::size_t, const Job& j) { return j.role; });
    run(model, limits, prefix, r);
    reconcile(r, cap);
    require(!r.find(10).nodes_evaluated && r.winner() != 10, "excluded root");
    return r;
}

void same(const Report& a, const Report& b) {
    require(a.winner() == b.winner() && a.nodes_evaluated == b.nodes_evaluated, "winner or cost");
    require(a.adjudication_mode == b.adjudication_mode &&
            a.adjudication_panel_draws == b.adjudication_panel_draws, "adjudication");
    for (const auto& job : a.candidates)
        require(static_cast<const Assessment&>(job) == b.find(job.id), "assessment");
    require(a.trials.size() == b.trials.size(), "length");
    const auto signature = [](const Report& r, Trial t) {
        return std::tuple{r.candidates[t.candidate].id, t.phase, t.draw, t.before, t.after, t.limit,
                          t.reused_depth, t.value, t.complete};
    };
    for (std::size_t i = 0; i < a.trials.size(); ++i)
        require(signature(a, a.trials[i]) == signature(b, b.trials[i]), "trial order");
}

void summary(const char* scenario, const Report& r, bool verbose) {
    std::cout << scenario << " screen " << r.screen_nodes_spent << " contender " << r.contender_nodes_spent
              << " final " << r.final_nodes_spent << " draws " << r.adjudication_panel_draws
              << " winner " << r.winner() << " A " << r.find(1).total_score << " B " << r.find(2).total_score
              << " visits " << r.find(7).root_visits << '\n';
    if (!verbose) return;
    for (const auto& t : r.trials)
        std::cout << "trial " << scenario << ' ' << static_cast<int>(t.phase) << ' '
                  << r.candidates.at(t.candidate).id << ' ' << t.draw << ' ' << t.before << ' ' << t.after
                  << ' ' << t.limit << ' ' << t.reused_depth << ' ' << t.value << ' ' << t.complete << '\n';
    for (const auto& p : r.panels)
        std::cout << "panel " << scenario << ' ' << static_cast<int>(p.phase) << ' ' << p.draw << ' '
                  << p.size << ' ' << p.complete << '\n';
}

// Two optional entries can straddle a cut. Restoring the first
// displaced ordinary entry must skip the second, unqualified probe.
void joint_admission() {
    Limits limits{96, 4, 8, 0, 25, 0, false, true, false, false};
    std::vector<int> ranked, scores;
    int examples = 0;
    for (int n = 1; n <= 8; ++n) {
        ranked.push_back(n - 1);
        scores.push_back(-n * n);
        for (int bits = 0; bits < (1 << n); ++bits) {
            const auto marked = [&](int id) { return (bits & (1 << id)) != 0; };
            schedule_portfolio(limits, ranked, [&](std::size_t, int id) {
                return marked(id) ? Role::optional : Role::ordinary;
            });
            for (int id : ranked) require(limits.optional_root(id) == marked(id), "stale label");
            for (int cap = 0; cap <= n + 1; ++cap) for (int base : {2, 4})
                for (int gap : {0, 7, 13}) {
                    const auto cut = [&](bool ordinary) {
                        std::vector<int> result;
                        for (int id : ranked) {
                            if (ordinary && marked(id)) continue;
                            const int k = static_cast<int>(result.size());
                            if (k == cap || k > base || (k == base && scores[result.back()] - scores[id] > gap))
                                break;
                            result.push_back(id);
                        }
                        return result;
                    };
                    auto expected = cut(false);
                    for (int required : cut(true)) {
                        if (static_cast<int>(expected.size()) == cap) break;
                        if (std::find(expected.begin(), expected.end(), required) == expected.end())
                            expected.push_back(required);
                    }
                    require(panel_selection(ranked, scores, base, gap, true, cap, limits) == expected,
                            "changed competitive cut");
                    ++examples;
                }
        }
    }
    require(examples > 25000, "missing panel coverage");
}

void joint_streams() {
    for (int cap : {64, 96, 128}) for (Load price : {Load::costless, Load::shuffled}) {
        const auto evaluate = [&](bool reverse) {
            Network model{price};
            Report r;
            r.candidates = {Job(1, 80), Job(2, 79, Role::optional), Job(3, 72, Role::optional),
                            Job(4, 90), Job(5, 60), Job(6, 81), Job(7, 2000, Role::excluded)};
            if (reverse) std::reverse(r.candidates.begin(), r.candidates.end());
            Limits cfg{cap, 4, 8, 0, 25, 0, false, true, false, false};
            schedule_portfolio(cfg, r.candidates, [](std::size_t, const Job& j) { return j.role; });
            run(model, cfg, r.candidates.size(), r);
            reconcile(r, cap);
            int time = 0, ordinary = 0;
            for (const auto& path : r.paths) {
                const auto& v = path.attempt;
                const bool extra = r.candidates.at(v.candidate).role == Role::optional;
                require(v.draw == (extra ? time : ordinary++), "ordinary series shifted");
                ++time;
            }
            require(ordinary >= 4 && time >= ordinary + 2, "missing participant");
            return r;
        };
        same(evaluate(false), evaluate(true));
    }
}

void boundary(bool verbose) {
    const auto a = solve(Load::boundary, 8, 8, 0, 0);
    const auto b = solve(Load::boundary, 8, 8, 68, 1);
    const auto cheap = solve(Load::boundary, 8, 8, 1, 0);
    const auto partial = solve(Load::partial, 8, 8, 0, 0);
    summary("ordinary", a, verbose);
    summary("eligible", b, verbose);
    summary("screened", cheap, verbose);
    summary("partial", partial, verbose);
    require(a.screen_nodes_spent == 8 && a.contender_nodes_spent == 35 && a.final_nodes_spent == 48, "cost A");
    require(b.screen_nodes_spent == 9 && b.contender_nodes_spent == 36 && b.final_nodes_spent == 30, "cost B");
    require(a.adjudication_panel_draws == 3 && b.adjudication_panel_draws == 2, "common samples");
    require(a.winner() == 2 && b.winner() == 1 && b.find(9).allocator_stage_reached == 2, "reversal");
    require(a.adjudication_finalists == 2 && b.adjudication_finalists == 2, "ordinary qualification");
    for (int i = 1; i <= 8; ++i) {
        require(a.find(i).allocator_stage_reached == b.find(i).allocator_stage_reached, "ordinary stage");
        require(static_cast<const Assessment&>(a.find(i)) == cheap.find(i), "screen cross-talk");
    }
    require(partial.nodes_evaluated == 91 && partial.winner() == 1 && !partial.panels.back().complete, "truncation");
    require(partial.adjudication_panel_draws == 2 && partial.find(1).total_score == b.find(1).total_score &&
            partial.find(2).total_score == b.find(2).total_score, "partial comparison");
    // The spare screen allowance can finish a round that was already
    // authorized. It cannot buy another draw, a new finalist, or a probe.
    const auto finish = solve(Load::partial, 8, 8, 0, 0, 96, 0, true);
    require(finish.adjudication_panel_draws == 3 && finish.panels.back().complete &&
            finish.nodes_evaluated == 95 && finish.winner() == 2, "unused screen allowance stranded a final draw");
    const auto closed = solve(Load::boundary, 8, 8, 68, 1, 96, 0, true);
    require(closed.nodes_evaluated == b.nodes_evaluated && closed.adjudication_panel_draws == 2 &&
            closed.winner() == b.winner(), "spare screens started a new draw");
    require(finish.trials.size() == partial.trials.size(), "added a new trial");
    for (std::size_t j = 0; j < finish.trials.size(); ++j) {
        const auto& x = partial.trials[j];
        const auto& y = finish.trials[j];
        require(x.candidate == y.candidate && x.phase == y.phase && x.draw == y.draw && x.before == y.before &&
                x.limit == 91 && y.limit == (y.phase == Phase::final_panel ? 96 : 91), "admission changed");
        if (x.complete) require(y.complete && x.after == y.after && x.value == y.value, "changed prefix");
    }
}

// Route 2 has a competitor on the third lane. A short search only sees
// blocked lanes. A genuine absence, a cutoff and a paid response differ.
struct Lanes : Network {
    bool absent;
    std::array<int, 3> clear{}, pending{};
    auto checkpoint(Job& j) {
        return [this, i = j.id, prior = pending.at(j.id)] { pending.at(i) = prior; };
    }
    auto play(State s, const Job& j, Notes& n) {
        ++pending.at(j.id);
        return Network::play(s, j, n);
    }
    void uncontested(const Job& job) { ++clear.at(job.id); }
    std::vector<Response> responses(State state, int base, int cap, int& cursor, bool* truncated) const {
        if (absent || state.job == 1) return {};
        for (int i = 0; i < 3; ++i) if (!charge_node(cursor, cap, truncated)) return {};
        return {{state, base - 100, 0}};
    }
    std::vector<Counter> counters(Response, int, int&) const { return {}; }
};

void incomplete_reply() {
    for (int cap : {3, 6, 7, 8}) for (bool absent : {false, true}) {
        Report r;
        r.candidates = {Job(1, 120), Job(2, 180)};
        Lanes model{{Load::costless}, absent};
        Limits limits{cap, 4, 2, 0, 25, 0, false, true, false, false};
        schedule_portfolio(limits, r.candidates, [](std::size_t, const Job& j) { return j.role; });
        run(model, limits, 2, r);
        reconcile(r, cap);
        for (int i : {1, 2}) require(model.pending[i] == r.find(i).root_visits, "aborted change survived");
        if (cap == 3) {
            require(r.winner() == 2 && r.adjudication_panel_horizon == 1 && !r.find(1).root_visits,
                    "no confirmed tree trial should fall back to the screen");
        } else if (absent) {
            require(r.winner() == 2 && model.clear[2] > 0, "genuinely unopposed");
            require(!r.paths.at(1).reply_cut && r.paths.at(1).depth == 1, "unopposed marked truncated");
        } else {
            require(r.winner() == 1 && !model.clear[2], "incomplete reply credited as unopposed");
            require(r.paths.at(1).reply_cut == (cap == 6) && r.paths.at(1).depth == (cap == 6 ? 1 : 2),
                    "cutoff vs observed reply");
            if (cap == 6) require(r.find(2).nodes_evaluated == 4 && !r.find(2).root_visits &&
                                 !r.trials.back().complete && r.adjudication_finalists == 1, "missing charge");
            else require(r.find(2).root_visits == 1 && r.find(2).total_score == 80, "observed response");
        }
    }
}

// Contracts 1 and 3 can book the same route. The two invoices and the
// dispatch authorizations stay distinct even when every forecast is shared.
struct Bookings : Network {
    bool proof = true;
    int fee = 0;
    std::array<int, 5> dispatch{};
    static int route(int id) { return id == 3 ? 1 : id; }
    bool same_projection(const Job& a, const Job& b) const {
        return proof && route(a.id) == route(b.id) && a.benefit == b.benefit;
    }
    std::pair<State, int> play(State s, const Job& j, Notes& note) const {
        require(legal(j), "unauthorized booking");
        note = j.id;
        return {{s.draw, route(j.id)}, j.benefit};
    }
    RiskScore score(const Job& j, std::vector<int> values) const {
        auto result = Network::score(j, std::move(values));
        result.total_score += j.id == 3 ? 1 : j.id == 1 ? -fee : 0;
        return result;
    }
    void bind(Job& j, int, Response r, Counter, int draw, Binding& actor) const {
        require(route(j.id) == r.state.job && draw == r.state.draw, "foreign response");
        actor = j.id;
    }
    void finish(Job& j, Notes note, Binding actor, bool) {
        require(j.id == note && (actor == 0 || actor == note), "mixed authorization");
        dispatch[j.id] = actor;
    }
};

void shared_bookings() {
    int checks = 0, reused = 0, transferred = 0, incomplete = 0;
    for (int cap = 64; cap <= 96; ++cap) for (int fee : {0, 50}) {
        for (int delta : {0, 1}) for (bool proof : {false, true}) {
            std::array<int, 3> order{1, 2, 3};
            do {
                Report r;
                for (int id : order) r.candidates.emplace_back(id, id == 3 ? 120 + delta : 120);
                r.candidates.emplace_back(4, 120, Role::excluded);
                Bookings model{{Load::aligned}};
                model.fee = fee;
                model.proof = proof;
                Limits limits{cap, 4, 8, 0, 25, 0, false, true, true, false};
                run(model, limits, r.candidates.size(), r);
                reconcile(r, cap);
                require(r.winner() == 3 && r.find(4).nodes_evaluated == 0, "incorrect offer");
                require(model.dispatch[3] == 3 && model.dispatch[1] == 1, "lost binding");
                int links = 0;
                for (auto t : r.trials) {
                    const int id = r.candidates[t.candidate].id;
                    if (!t.complete) ++incomplete;
                    if (fee && id == 3 && t.phase == Phase::final_panel && t.complete) {
                        require(t.shared_from < 0, "finalized from an eliminated booking");
                        ++transferred;
                    }
                    if (t.shared_from < 0) continue;
                    require(t.before == t.after && t.complete && id == 3 &&
                            r.candidates.at(t.shared_from).id == 1, "projection charge or identity");
                    const auto paid = std::find_if(r.trials.begin(), r.trials.end(), [&](Trial u) {
                        return u.candidate == t.shared_from && u.phase == t.phase && u.draw == t.draw;
                    });
                    require(paid != r.trials.end() && paid->complete && paid->value == t.value &&
                            paid->after <= t.before && paid->shared_from < 0, "pending or mismatched source");
                    ++links;
                    if (t.phase == Phase::final_panel) ++reused;
                }
                require((links > 0) == (proof && !delta), "shared from score tie or changed input");
                if (proof && !delta && !fee)
                    require(r.find(3).nodes_evaluated == 1 && r.find(3).total_score ==
                            r.find(1).total_score + 1, "lost individual settlement");
                ++checks;
            } while (std::next_permutation(order.begin(), order.end()));
        }
    }
    require(reused && transferred && incomplete, "missing projection boundaries");
    std::cout << "booking comparisons " << checks << ", shared final rows " << reused << '\n';
}

struct Annotated : Network {
    std::array<int, 10> last{}, bindings{};
    bool fail_upgrade = false;
    auto checkpoint(Job& job) {
        return [this, id = job.id, saved = last[job.id]] { last[id] = saved; };
    }
    auto play(State s, const Job& j, Notes& notes) {
        last[j.id] = s.draw;
        return Network::play(s, j, notes);
    }
    std::vector<Response> follow(Counter c, int cap, int& cursor, bool* truncated) const {
        if (!fail_upgrade) return Network::follow(c, cap, cursor, truncated);
        if (c.state.draw == 1) {
            // All routes remain blocked through the end of the slice.
            while (charge_node(cursor, cap, truncated)) {}
            return {};
        }
        if (!charge_node(cursor, cap, truncated)) return {};
        return {{c.state, c.score - 100, 1}};
    }
    void bind(Job& j, int, Response, Counter, int, Binding&) { ++bindings[j.id]; }
};

// The carrier knows which days have fixed schedules. With variable days
// the first two observations can agree and the third can reverse the order.
struct Timetable : Network {
    bool fixed = false, proof = false;
    int calls = 0;
    State draw(State seen, int i) {
        ++calls;
        return Network::draw(seen, fixed ? 0 : i);
    }
    bool constant_panel() const { return proof && fixed; }
};

void constant_schedules() {
    int shorter = 0, delayed = 0;
    for (int cap : {36, 48, 64, 80, 95, 96, 128, 320}) {
        for (auto load : {Load::costless, Load::aligned, Load::shuffled, Load::boundary}) {
            for (int n = 2; n <= 9; ++n) for (bool fixed : {false, true}) {
                auto schedule = [&](bool proof) {
                    Timetable model{{load}, fixed, proof};
                    Limits limits{cap, 4, 8, 0, 25, 1, false, true, true, false};
                    Report r;
                    for (int j = 1; j <= n; ++j)
                        r.candidates.emplace_back(j, j <= 2 ? 122 - 2*j : 40 - j);
                    run(model, limits, n, r);
                    reconcile(r, cap);
                    require(model.calls == r.determinizations_used, "invented timetable observations");
                    return r;
                };
                const auto a = schedule(false), b = schedule(true);
                if (!fixed) {
                    same(a,b);
                    delayed += b.winner() == 2 && b.adjudication_panel_draws >= 3;
                    continue;
                }
                require(a.winner() == b.winner() && a.adjudication_mode == b.adjudication_mode &&
                        a.adjudication_finalists == b.adjudication_finalists &&
                        a.screen_nodes_spent == b.screen_nodes_spent &&
                        a.contender_nodes_spent == b.contender_nodes_spent &&
                        a.final_nodes_spent >= b.final_nodes_spent, "constant adjudication changed");
                for (const auto& old : a.candidates) {
                    const auto& job = b.find(old.id);
                    require(old.base_score == job.base_score && old.total_score == job.total_score &&
                            old.expected_belief_score == job.expected_belief_score &&
                            old.worst_belief_score == job.worst_belief_score &&
                            old.allocator_stage_reached == job.allocator_stage_reached, "changed rank");
                }
                if (a.trials.size() != b.trials.size()) {
                    ++shorter;
                    require(b.adjudication_panel_draws == 2 &&
                            b.adjudication_panel_horizon == 4 && a.nodes_evaluated > b.nodes_evaluated,
                            "skipped a required draw");
                }
            }
        }
    }
    // Even a declared proof cannot override a discrepancy already observed.
    struct Conflict : Timetable {
        State draw(State seen, int j) {
            ++calls;
            return Network::draw(seen, j == 1 ? 2 : 0);
        }
    };
    auto mismatch = [&](bool proof) {
        Conflict model{{{Load::boundary}, true, proof}};
        Report r;
        r.candidates = {Job(1,120), Job(2,118)};
        Limits limits{128, 4, 8, 0, 25, 0, false, true, true, false};
        run(model, limits, 2, r);
        reconcile(r, 128);
        require(r.adjudication_panel_draws >= 3, "ignored contradiction");
        return r;
    };
    same(mismatch(false),mismatch(true));
    require(shorter > 0 && delayed > 0, "missing proof and negative controls");
    std::cout << "fixed timetable savings " << shorter << " delayed reversals " << delayed << '\n';
}

// Each manifest starts with one paid dispatch. It can close after a free
// check or require additional paid route probes. Rejected probes are real
// work. A stopped panel may change the bill, never the prior obligation.
struct Manifests : Network {
    int remaining, first, second;
    bool duplicate;
    int risk = 0;
    std::array<int, 3> last{};
    bool exact = false;
    bool resolves_at_limit() const { return exact; }
    int producer(int id) const { return duplicate && id == 2 ? 1 : id; }
    bool same_projection(const Job& a, const Job& b) const {
        return producer(a.id) == producer(b.id);
    }
    auto checkpoint(Job& j) {
        return [this, i = j.id, previous = last[j.id]] { last[i] = previous; };
    }
    auto play(State s, Job& j, Notes&) {
        last[j.id] = s.draw;
        s.job = producer(j.id);
        const int a = s.draw < 4 ? (s.draw ? 4 : 0) : risk;
        return std::pair{s, risk ? (s.job ? 3 : a) : j.benefit};
    }
    std::vector<Response> responses(State s, int, int cap, int& cursor, bool* cut) const {
        // Two independent producers. An optional third contract has a
        // separate screening cost, then reuses only a proved projection.
        const int prefix = s.draw < 2 ? 8 : s.draw == 2 ? 40 : 96 - 56 - remaining - int(duplicate);
        const int amount = s.draw < 4 ? (s.job ? prefix / 2 : prefix - prefix / 2)
                                     : s.draw >= 8 ? 8 : s.job ? second : first;
        for (int used = 1; used < amount; ++used)
            if (!charge_node(cursor, cap, cut)) break;
        return {};
    }
};

Report manifests(int balance, int a, int b, bool extend, bool duplicate = false, int risk = 0,
                 bool exact = false) {
    Manifests m{{Load::costless}, balance, a, b, duplicate, risk};
    m.exact = exact;
    Limits lim{96, 4, 3, 0, 25, 0, false, true, true, false};
    lim.extend_final_draws = extend;
    Report r;
    r.candidates = {Job(0, 10), Job(1, 10)};
    if (duplicate) r.candidates.emplace_back(2, 10);
    halving(m, lim, duplicate ? std::vector<int>{0, 1, 2} : std::vector<int>{0, 1}, r);
    reconcile(r, 96);
    const int n = r.adjudication_panel_draws;
    require(r.adjudication_finalists == 2 + duplicate && n >= 4, "changed manifest admission");
    for (const auto& c : r.candidates) {
        require(c.risk_support == n && c.effective_visits == n, "partial manifest vote");
        if (c.id < 2) require(m.last[c.id] == n - 1, "retained an abandoned reservation");
    }
    return r;
}

void residual_draws() {
    const auto prior = manifests(15, 8, 5, false);
    const auto next = manifests(15, 8, 5, true);
    require(prior.nodes_evaluated == 81 && prior.adjudication_panel_draws == 4 &&
            next.nodes_evaluated == 94 && next.adjudication_panel_draws == 5, "missed affordable draw");
    int accepted = 0, rejected = 0;
    for (bool duplicate : {false, true}) {
        for (int remaining = 1; remaining < 18; ++remaining) {
            for (int a = 1; a <= 12; ++a) for (int b = 1; b <= 12; ++b) {
                // The second dispatch requires one credit after its opening,
                // even if no other route exists. The first one can use
                // that same credit to confirm its own empty result.
                auto r = manifests(remaining, a, b, true, duplicate);
                int n = 4, cash = remaining;
                while (cash >= 3) {
                    const int first = n < 8 ? a : 8, last = n < 8 ? b : 8;
                    if (first > cash - 2) { cash = 2; break; }
                    cash -= first;
                    if (last > cash) { cash = 0; break; }
                    cash -= last;
                    ++n;
                }
                require(r.nodes_evaluated == 96 - cash && r.adjudication_panel_draws == n,
                        "wrong paid suffix or admission");
                require((n == 4) == (remaining < a + std::max(b, 2)), "guard treated as a payment");
                if (n == 4) ++rejected;
                else ++accepted;
            }
        }
    }
    require(accepted && rejected, "no residual boundary");
    // Identical prefix. Cheap high outcomes enter the statistic; expensive
    // bad outcomes fail. The policy preserves evidence, not its distribution.
    auto base = manifests(12, 1, 1, false, false, 8);
    auto cheap = manifests(12, 1, 1, true, false, 8);
    auto costly = manifests(12, 11, 1, true, false, -8);
    require(base.winner() == 1 && cheap.winner() == 0 && costly.winner() == 1 &&
            cheap.adjudication_panel_draws == 8 && costly.adjudication_panel_draws == 4 &&
            costly.nodes_evaluated == 94 && costly.find(0).total_score == base.find(0).total_score,
            "unreported selection effect");
}

// At 94/96 a paid quote is still readable when the two remaining
// credits are held for the last dispatch. An unpaid quote must stop.
struct TerminalQuotes : Manifests {
    bool can_read;
    Counter best(Response r, int, int&, bool*) const { return {r.state, r.score, 0}; }
    struct ReplyPath {
        std::vector<Response> responses(TerminalQuotes& m, State s, int base, int cap,
                                        int& cursor, bool* cut) {
            auto out = m.Manifests::responses(s, base, cap, cursor, cut);
            if (s.draw == 4 && s.job == 0 && !*cut) out.push_back({s, base, 0});
            return out;
        }
        std::vector<Response> leaves(TerminalQuotes& m, State s, Response quote, Counter,
                                     int cap, int& cursor, bool* cut, TerminalCost& cost) {
            require(s.draw == 4 && s.job == 0 && cap == 94 && cursor == cap, "wrong quote limit");
            if (m.can_read && cost.reuse(cursor, cap)) return {quote};
            (void)charge_node(cursor, cap, cut);
            return {};
        }
    };
};

void last_paid_quote() {
    for (bool reuse : {false, true}) {
        TerminalQuotes model{{{Load::costless}, 4, 2, 1, false}, reuse};
        Limits lim{96, 4, 2, 0, 25, 0, false, true, true, false};
        lim.extend_final_draws = true;
        Report r;
        r.candidates = {Job(0, 10), Job(1, 10)};
        halving(model, lim, {0, 1}, r);
        reconcile(r, 96);
        require(r.adjudication_panel_draws == 4 + reuse && r.nodes_evaluated == 94 + reuse &&
                r.trials[r.trials.size() - 1 - reuse].composed_leaves == int(reuse) &&
                r.panels.back().complete == reuse, "lost paid quote or funded an unpaid one");
    }
}

// A no-cost answer can itself be nonempty. A new paid request must
// still set the incomplete flag, even after a complete partial answer.
struct LastRequest : Manifests {
    enum class Pending { none, response, counter, end };
    Pending pending;
    bool resolves_at_limit() const { return true; }
    Counter best(Response r, int cap, int& cursor, bool* cut) const {
        if (pending == Pending::counter) (void)charge_node(cursor, cap, cut);
        return {r.state, r.score, 0};
    }
    struct ReplyPath {
        std::vector<Response> responses(LastRequest& m, State s, int base, int cap,
                                        int& cursor, bool* cut) {
            auto out = m.Manifests::responses(s, base, cap, cursor, cut);
            if (s.draw == 4 && s.job == 1) {
                require(cursor == 96 && cap == cursor, "wrong end of invoice");
                // The dispatch already bought the contract's delay value.
                out.push_back({s, base, 0});
                if (m.pending == Pending::response) (void)charge_node(cursor, cap, cut);
            }
            return out;
        }
        std::vector<Response> leaves(LastRequest& m, State, Response quote, Counter, int cap,
                                     int& cursor, bool* cut, TerminalCost& cost) {
            if (m.pending == Pending::end || !cost.reuse(cursor, cap)) {
                (void)charge_node(cursor, cap, cut);
                return {};
            }
            return {quote};
        }
    };
};

void boundary_queries() {
    using P = LastRequest::Pending;
    for (auto pending : {P::none, P::response, P::counter, P::end}) {
        LastRequest model{{{Load::costless}, 2, 1, 1, false}, pending};
        Limits lim{96, 4, 2, 0, 25, 0, false, true, true, false};
        lim.extend_final_draws = true;
        Report r;
        r.candidates = {Job(0, 10), Job(1, 10)};
        halving(model, lim, {0, 1}, r);
        reconcile(r, 96);
        const bool ok = pending == P::none;
        require(r.nodes_evaluated == 96 && r.panels.back().complete == ok &&
                r.adjudication_panel_draws == 4 + ok && r.trials.back().composed_leaves == int(ok),
                "unknown reply used at zero balance");
        for (const auto& c : r.candidates)
            require(c.effective_visits == 4 + ok && model.last[c.id] == 3 + ok, "unfunded result bound");
    }

    // Online credit is compared to the full invoice, including exact
    // exhaustion. A protected cap can only eliminate failed charges.
    int extra = 0, full = 0;
    for (bool duplicate : {false, true}) for (int rest = 1; rest < 18; ++rest)
        for (int a = 1; a <= 12; ++a) for (int b = 1; b <= 12; ++b) {
            const auto now = manifests(rest, a, b, true, duplicate, 0, true);
            int n = 4, left = rest;
            while (left >= 2) {
                const int x = n < 8 ? a : 8, y = n < 8 ? b : 8;
                if (x + y > left) {
                    left = int(x >= left);
                    break;
                }
                left -= x + y;
                ++n;
            }
            require(now.nodes_evaluated == 96 - left && now.adjudication_panel_draws == n,
                    "paid or lost an unfunded query");
            if (n > 4 && rest == a + b && b == 1) ++extra;
            ++full;
        }
    require(full == 4896 && extra == 24, "inadequate boundary coverage");
}

// An adapter can fail without exhausting every credit. Such a draw
// already has a partial cache. It cannot be used as a fresh opening.
struct Interrupted : Network {
    std::vector<Response> responses(State s, int base, int, int&, bool* cut) const {
        if (s.draw == 1) {
            require(cut != nullptr, "missing incomplete flag");
            *cut = true;
            return {};
        }
        return {{s, base, 0}};
    }
    Counter best(Response r, int, int&, bool*) const { return {r.state, r.score, 0}; }
    std::vector<Response> follow(Counter, int cap, int& cursor, bool* cut) const {
        for (int i = 0; i < 39; ++i) require(charge_node(cursor, cap, cut), "lost upgrade");
        return {};
    }
};

void interrupted_draw() {
    Interrupted model{{Load::partial}};
    Limits lim{96, 4, 2, 0, 25, 0, false, true, true, false};
    lim.extend_final_draws = true;
    Report r;
    r.candidates = {Job(0, 9), Job(1, 11)};
    halving(model, lim, {0, 1}, r);
    reconcile(r, 96);
    require(r.nodes_evaluated == 81 && r.panels.size() == 3 && !r.panels[1].complete &&
            r.panels[2].complete && r.adjudication_panel_draws == 1, "resumed interrupted draw");
}

void incomplete_panel() {
    for (bool fail_upgrade : {false, true}) {
        Report r;
        r.candidates = {Job(1, 120), Job(2, 118)};
        if (!fail_upgrade) for (int i = 3; i <= 8; ++i) r.candidates.emplace_back(i, i <= 6 ? 70 - i : 9 - i);
        Annotated model{{Load::partial}};
        model.fail_upgrade = fail_upgrade;
        Limits limits{96, 4, 8, 0, 25, 0, false, true, true, false};
        if (!fail_upgrade) limits.screen_mode = 1;
        run(model, limits, r.candidates.size(), r);
        reconcile(r, 96);
        require(!r.panels.back().complete && r.adjudication_panel_draws == 2, "partial panel accepted");
        require(r.adjudication_panel_horizon == (fail_upgrade ? 3 : 4), "wrong comparison basis");
        for (int i : {1, 2}) {
            require(model.last[i] == 1, "annotation from an excluded panel");
            require(model.bindings[i] == 1, "binding from a discarded upgrade");
        }
    }
}

// An expansion opens on the last step of the prefix. The first four
// entries can spend 21 nodes each, leaving five for two eligible entries.
// One blocked lane precedes the valid response on every route.
struct Delayed : Network {
    bool delayed_expansion = false;
    std::vector<Response> responses(State s, int base, int cap, int& cursor, bool* cut) const {
        for (int i = 0; i < 2; ++i) if (!charge_node(cursor, cap, cut)) return {};
        return {{s, base - 1, 0}};
    }
    std::vector<Counter> counters(Response r, int, int&) const { return {{r.state, r.score, 0}}; }
    std::vector<Response> follow(Counter c, int cap, int& cursor, bool* cut) const {
        const int lanes = delayed_expansion && c.state.job == 0 ? 21 : 18;
        for (int i = 0; i < lanes; ++i) if (!charge_node(cursor, cap, cut)) break;
        return {};
    }
};

// A fixed price list is not a proof about the rest of the decision.
// A provider may explicitly certify the complete terminal tree contract.
struct FixedDispatch : Network {
    bool proof = false;
    int variant = 0;
    bool fixed_terminal_tree() const { return proof; }
    bool constant_panel() const { return true; }
    std::pair<State, int> play(State s, const Job& j, Notes& notes) const {
        auto v = Network::play(s, j, notes);
        if (variant == 1 && s.draw == 2) --v.second;
        if (variant == 2 && s.draw > 10 && j.id == 0) v.second -= 80;
        return v;
    }
    std::vector<Response> responses(State s, int base, int cap, int& cursor, bool* cut) const {
        if (variant == 3 && s.job == 1 && charge_node(cursor, cap, cut)) return {{s, base - 3, 0}};
        if (variant == 4) (void)charge_node(cursor, cap, cut);
        if (variant == 5 && s.draw == 0 && cut) *cut = true;
        return {};
    }
};

void fixed_dispatch() {
    const auto dispatch = [](bool proof, int n, int prefix, int variant, int low, int seed) {
        FixedDispatch field{{Load::costless}, proof, variant};
        Report report;
        Limits limits{96, 4, 8, low, 25, 0, false, true, false, false};
        limits.stable_roots = true;
        for (int j = 0; j < n; ++j) {
            const int ordinary = (seed * (j + 7) + j * 31) % 15 - 7;
            report.candidates.emplace_back(j, variant ? 23 : ordinary);
        }
        if (!variant && (seed % 5 == 1)) report.candidates.back().benefit = 15;
        if (!variant && (seed % 7 == 2)) {
            report.candidates.front().benefit = top_value;
            report.candidates.back().benefit = low_value;
        }
        if (n > 3 && seed % 3 == 0) report.candidates[1].role = Role::excluded;
        if (prefix > 2 && seed % 4 == 1) {
            limits.probe_index = 2;
            report.candidates[2].role = Role::optional;
        }
        run(field, limits, static_cast<std::size_t>(prefix), report);
        reconcile(report, 96);
        return report;
    };
    int saved = 0, unchanged = 0;
    for (int seed = 0; seed < 1024; ++seed) {
        const int n = 2 + seed % 7;
        const int prefix = 2 + ((seed / 7) % (n - 1));
        const auto full = dispatch(false, n, prefix, 0, 0, seed);
        const auto less = dispatch(true, n, prefix, 0, 0, seed);
        require(less.chosen_candidate_id == full.chosen_candidate_id &&
                less.adjudicated == full.adjudicated && less.nodes_evaluated <= full.nodes_evaluated,
                "dispatch changed winner, eligibility or cap");
        const bool stopped = less.nodes_evaluated < full.nodes_evaluated;
        if (stopped) ++saved;
        else ++unchanged;
        for (int i = 0; i < n; ++i) {
            const auto& a = full.candidates[i];
            const auto& b = less.candidates[i];
            require(a.total_score == b.total_score && a.expected_belief_score == b.expected_belief_score &&
                    a.worst_belief_score == b.worst_belief_score && a.search_horizon == b.search_horizon &&
                    a.risk_support >= b.risk_support && b.risk_support == b.root_visits,
                    "dispatch changed score or padded visits");
            if (stopped && b.role != Role::excluded) require(b.root_visits >= 2, "forgot a late or optional root");
        }
        for (std::size_t i = 0; i < less.trials.size(); ++i) {
            const auto& a = full.trials[i];
            const auto& b = less.trials[i];
            require(a.phase == b.phase && a.draw == b.draw && a.candidate == b.candidate && a.value == b.value &&
                    a.before == b.before && a.after == b.after && a.complete == b.complete, "dispatch prefix");
        }
    }
    require(saved > 0 && unchanged > 0, "missing widening or fixed cases");
    for (int kind : {1, 2, 3, 4, 5}) {
        // A third draw contradicts the claim, an uncertified late strike,
        // an actual branch, a charged failed request and an interrupted visit.
        const auto base = dispatch(false, 3, 3, kind, 0, 4);
        const auto test = dispatch(kind != 2, 3, 3, kind, 0, 4);
        require(base.nodes_evaluated == test.nodes_evaluated && base.chosen_candidate_id == test.chosen_candidate_id &&
                base.nodes_evaluated >= 94, "terminal proof overreach");
        if (kind == 2) require(base.winner() != 0, "late evidence was ignored");
    }
    require(dispatch(true, 3, 3, 0, 2, 4).nodes_evaluated >= 94, "explicit visit schedule");
}

void small_ledgers() {
    struct Direct : Network {
        void deepen(int cap, int& cursor, Screen&, Job&) const {
            while (cursor < cap) ++cursor;
        }
    } model{{Load::boundary}};
    for (const bool use_tree : {true, false}) for (const bool single : {true, false}) {
        for (int n : {1, 2, 4}) for (int budget : {1, 2, 5, 96}) {
            Limits limits{budget, 4, 8, 0, 25, 0, single, use_tree, false, false};
            Report report;
            for (int i = 0; i < n; ++i) report.candidates.emplace_back(i + 1, 100 - i);
            run(model, limits, report.candidates.size(), report);
            reconcile(report, budget);
            require(report.screen_nodes_spent == std::min(n, budget), "initial screen costs");
            if (single || n == 1) require(report.nodes_evaluated == std::min(n, budget), "extra work");
            if (!single && !use_tree && n > 1) require(report.nodes_evaluated == budget, "branch costs");
        }
    }
}

void first_sweep() {
    Report r;
    r.candidates = {Job(0, 1, Role::optional), Job(1, 80), Job(2, 79), Job(3, 78),
                    Job(4, 77), Job(5, 76), Job(6, 75)};
    Limits cfg{96, 4, 8, 0, 25, 0, false, true, false, false};
    schedule_portfolio(cfg, r.candidates, [](std::size_t, const Job& j) { return j.role; });
    Delayed model{{Load::costless}};
    run(model, cfg, 5, r);
    reconcile(r, 96);
    require(r.adjudication_mode == "ismcts_ucb" && r.nodes_evaluated == 96, "wrong allocator");
    require(r.find(5).root_visits == 1 && r.find(5).opponent_reply_coverage == 1, "due entry lost its reply");
    require(!r.find(6).root_visits && r.find(6).nodes_evaluated == 1, "premature opening");
    // A repeat can also sit just before the scheduled expansion.
    Report later;
    later.candidates = {Job(0, 1, Role::optional), Job(1, 80), Job(2, 79), Job(3, 78),
                        Job(4, 77), Job(5, 76), Job(6, 75)};
    model.delayed_expansion = true;
    run(model, cfg, 3, later);
    reconcile(later, 96);
    require(later.find(1).root_visits == 2 && later.find(3).root_visits == 1 &&
            later.find(3).opponent_reply_coverage == 1 && !later.find(4).root_visits,
            "repeat exhausted following entry");
}

void ordering(bool verbose) {
    int checks = 0;
    for (int n : {4, 6, 7, 8}) for (int wide : {0, 1, 3}) for (int budget : {64, 78, 90, 95, 96, 97, 128})
    for (int bid : {-68, 0, 1, 68, 180}) for (Load load : {Load::shuffled, Load::costless}) {
        const int prefix = n - wide;
        const auto a = solve(load, n, prefix, bid, 0, budget);
        for (int change : {1, 2, 3}) {
            same(a, solve(load, n, prefix, bid, prefix, budget, change));
            ++checks;
        }
    }
    const auto ordinary = solve(Load::narrow, 7, 7, 0, 0);
    const auto early = solve(Load::narrow, 7, 7, -1, 0);
    const auto late = solve(Load::narrow, 7, 7, 1, 0);
    summary("narrow", ordinary, verbose);
    summary("early", early, verbose);
    summary("late", late, verbose);
    const auto before = solve(Load::aligned, 7, 7, -1, 0);
    const auto after = solve(Load::aligned, 7, 7, 1, 0);
    summary("equal_early", before, verbose);
    summary("equal_late", after, verbose);
    for (int i = 1; i <= 7; ++i)
        require(before.find(i).nodes_evaluated == 12 && after.find(i).nodes_evaluated == 12, "equal bills");
    require(before.winner() == 2 && after.winner() == 2, "sample shift");
    require(ordinary.find(7).root_visits && early.find(7).root_visits && late.find(7).root_visits,
            "first eligible visit displaced");
    for (int i = 1; i <= 7; ++i)
        require(static_cast<const Assessment&>(before.find(i)) == after.find(i), "unaligned contributions");

    // The first widened job opens at iteration four, even with an
    // additional eligible offer in the prefix. Check the sample itself.
    for (int prefix : {2, 3, 4, 5}) {
        auto run = [&](int extra) {
            const auto r = solve(Load::shuffled, 7, prefix, extra, 0);
            std::array<int, 8> first{};
            first.fill(-1);
            for (const auto& trial : r.trials) {
                const int id = r.candidates[trial.candidate].id;
                if (trial.phase == Phase::tree && id > 0 && id <= 7 && first[id] == -1)
                    first[id] = trial.draw;
            }
            return first;
        };
        const auto base = run(0);
        const auto extra = run(-1);
        require(base[prefix + 1] == std::max(4, prefix) && extra[prefix + 1] == base[prefix + 1],
                "widening sample");
    }
    std::cout << "permutation comparisons " << checks << '\n';
}

// The dispatch rule has its own view of what follows a booked route.
// Its first and last reads must remain paired even when the panel pauses
// for a different job or revisits the same job on another draw.
struct DispatchLedger : Network {
    int opened = 0, resumed = 0;
    struct ReplyPath {
        State previous{-1, -1};
        auto responses(DispatchLedger& m, State s, int base, int cap, int& cursor, bool* cut) {
            require(previous.job < 0 || (previous.job == s.job && previous.draw == s.draw), "scope escaped");
            previous = s;
            ++m.opened;
            return m.responses(s, base, cap, cursor, cut);
        }
        auto follow(DispatchLedger& m, State s, Counter c, int cap, int& cursor, bool* cut) {
            require(previous.job == s.job && previous.draw == s.draw &&
                    c.state.job == s.job && c.state.draw == s.draw, "crossed booking paths");
            ++m.resumed;
            return m.follow(c, cap, cursor, cut);
        }
    };
};

// Two unavailable carriers can be certified once. Quoting a job still
// has two real replies. Reusing failed quotes must not silently convert
// a deeper comparison of two jobs into a shallower comparison of three.
struct Quotes : Network {
    bool reuse, learned = false;
    int unavailable = 2;
    struct ReplyPath {
        int skipped = 0;
        int avoided_probes() const { return skipped; }
        auto responses(Quotes& m, State s, int base, int cap, int& cursor, bool* cut,
                       const std::array<int, 2>* price = nullptr, ReuseCost* credits = nullptr) {
            std::vector<Response> found;
            if (m.reuse && m.learned) skipped = m.unavailable;
            else {
                for (int i = 0; i < m.unavailable; ++i) if (!charge_node(cursor, cap, cut)) return found;
                m.learned = true;
            }
            for (int i = 0; i < 2; ++i) {
                if (!(price && credits->reuse(cursor, cap)) && !charge_node(cursor, cap, cut)) break;
                found.push_back({s, base + (price ? (*price)[i] : i), i});
            }
            return found;
        }
        auto follow(Quotes& m, State, Counter c, int cap, int& cursor, bool* cut) {
            return m.follow(c, cap, cursor, cut);
        }
    };
};

// Four separately authorized jobs can have exactly the same route and
// replies. A shared forecast does not release their admission allowance.
struct SharedQuotes : Quotes {
    bool share;
    int first = 1;
    // A completed offer can supply a fixed carrier surcharge for this draw.
    // Each receiver keeps its own booking, contract price and reply state.
    bool share_prices = false;
    struct Round {
        ReuseCost& credits;
        bool enabled, ready = false;
        std::array<int, 2> charges{};
        auto responses(ReplyPath& path, SharedQuotes& m, State s, int base,
                       int cap, int& cursor, bool* cut) {
            auto replies = path.responses(m, s, base, cap, cursor, cut, ready ? &charges : nullptr, &credits);
            if (enabled && !ready && replies.size() == charges.size())
                for (std::size_t i = 0; i < charges.size(); ++i) charges[i] = replies[i].score - base;
            return replies;
        }
        void finish(bool ok) { ready = enabled && ok; }
    };
    Round contender_round(int, ReuseCost& credits) const { return Round{credits, share_prices}; }
    bool same_projection(const Job& a, const Job& b) const {
        return share && first <= a.id && a.id <= 4 && first <= b.id && b.id <= 4 && a.benefit == b.benefit;
    }
    std::pair<State, int> play(State s, const Job& j, Notes&) const {
        return {{s.draw, first <= j.id && j.id <= 4 ? first : j.id}, j.benefit};
    }
};

void admission_after_sharing() {
    const auto quote = [](bool reuse, bool share) {
        SharedQuotes model{{{Load::aligned}, reuse}, share};
        Limits limits{96, 4, 8, 0, 25, 1, false, true, true, false};
        Report r;
        for (int i = 1; i <= 12; ++i) r.candidates.emplace_back(i, i <= 4 ? 120 : 120 - i);
        run(model, limits, 8, r);
        reconcile(r, 96);
        return r;
    };
    for (bool cache : {false, true}) {
        const auto plain = quote(cache, false);
        const auto shared = quote(cache, true);
        require(plain.contender_nodes_spent == (cache ? 26 : 36) &&
                    shared.contender_nodes_spent == (cache ? 14 : 18), "wrong bill for the common route");
        require(plain.adjudication_finalists == 2 && shared.adjudication_finalists == 2,
                "reusing the quote changed admission");
        require(plain.winner() == shared.winner() && shared.adjudication_panel_draws > plain.adjudication_panel_draws,
                "common route did not preserve the choices and deepen the comparison");
    }
    int comparisons = 0, twice = 0, extra = 0;
    // Vary the admission threshold around both cuts. A later producer can
    // itself skip already answered quotes. The extra bid can pay or receive.
    for (int cap = 88; cap <= 174; ++cap) for (int first : {1, 2}) {
        for (int probe : {0, 1, 2, 4, 6}) for (bool reversed : {false, true}) {
            const auto submit = [&](bool cache, bool share) {
                SharedQuotes model{{{Load::aligned}, cache}, share, first};
                Limits limits{cap, 4, 8, 0, 25, 1, false, true, true, false};
                Report r;
                for (int i = 1; i <= 12; ++i)
                    r.candidates.emplace_back(i, i <= 4 ? 120 : 120 - i,
                                              i == probe ? Role::optional : Role::ordinary);
                if (reversed) std::reverse(r.candidates.begin(), r.candidates.begin() + 8);
                schedule_portfolio(limits, r.candidates, [](std::size_t, const Job& j) { return j.role; });
                run(model, limits, 8, r);
                reconcile(r, cap);
                return r;
            };
            const auto ref = submit(false, false);
            require(ref.adjudication_panel_horizon == 4, "insufficient reference coverage");
            for (bool cache : {false, true}) {
                const auto shared = submit(cache, true);
                require(ref.adjudication_finalists == shared.adjudication_finalists &&
                        ref.adjudication_panel_draws <= shared.adjudication_panel_draws, "changed finalist access");
                for (const auto& j : shared.candidates)
                    require(j.allocator_stage_reached == ref.find(j.id).allocator_stage_reached,
                            "changed booking eligibility");
                const auto contenders = [](const Report& r) {
                    std::vector<std::tuple<int, int, int>> out;
                    for (const auto& t : r.trials) if (t.phase == Phase::contender && t.complete)
                        out.emplace_back(r.candidates.at(t.candidate).id, t.draw, t.value);
                    return out;
                };
                const auto sequence = contenders(ref);
                require(!sequence.empty() && sequence == contenders(shared), "changed second comparison");
                twice += std::get<1>(sequence.back()) == 1;
                extra += shared.adjudication_panel_draws > ref.adjudication_panel_draws;
                ++comparisons;
            }
        }
    }
    require(twice > 0 && twice < comparisons && extra > 0, "missing gate boundaries");
    std::cout << "offer comparisons " << comparisons << ", two rounds " << twice << ", longer " << extra << '\n';
}

void common_surcharge() {
    int projected = 0, cuts = 0, longer = 0;
    for (int cap : {24, 32, 34, 36, 38, 40, 44, 62, 64, 72, 85, 88, 89, 90, 91, 94, 95, 96, 97, 112, 151})
    for (int first : {1, 2})
    for (int probe : {0, 1, 2, 4, 5, 6})
    for (bool reversed : {false, true})
    for (bool old_cache : {false, true})
    for (bool alias : {false, true}) {
        const auto compute = [&](bool enabled) {
            // Extra unavailable carriers force cuts within the early comparison.
            SharedQuotes model{{{Load::aligned}, old_cache, false, cap < 64 ? 6 : 2}, alias, first, enabled};
            Limits limits{cap, 4, 8, 0, 25, 1, false, true, true, false};
            Report r;
            for (int i = 1; i <= 12; ++i)
                r.candidates.emplace_back(i, i <= 4 ? 120 : 120 - i,
                                          i == probe ? Role::optional : Role::ordinary);
            if (reversed) std::reverse(r.candidates.begin(), r.candidates.begin() + 8);
            schedule_portfolio(limits, r.candidates, [](std::size_t, const Job& j) { return j.role; });
            run(model, limits, 8, r);
            reconcile(r, cap);
            return r;
        };
        const auto ref = compute(false);
        const auto paid = compute(true);
        int returned = 0;
        for (std::size_t i = 0; i < ref.trials.size(); ++i) {
            const auto& a = ref.trials[i];
            if (a.phase == Phase::final_panel) break;
            const auto& b = paid.trials.at(i);
            returned += b.reused_steps;
            require(a.phase == b.phase && a.candidate == b.candidate && a.draw == b.draw &&
                    a.value == b.value && a.complete == b.complete && a.shared_from == b.shared_from &&
                    a.after == b.after + returned, "a recovered surcharge changed admission work");
            cuts += !a.complete && returned > 0;
            projected += b.shared_from >= 0 && returned > 0;
        }
        require(ref.contender_nodes_spent == paid.contender_nodes_spent + returned,
                "a surcharge was returned twice");
        const auto seats = [](const Report& r) {
            std::vector<int> ids;
            // Before either version can finish the opening panel, a
            // truncated list may end early. Check only complete lists.
            for (auto& t : r.trials)
                if (t.phase == Phase::final_panel && !t.draw) ids.push_back(t.candidate);
            return ids;
        };
        const auto before = seats(ref), after = seats(paid);
        require(after.size() >= before.size() && std::equal(before.begin(), before.end(), after.begin()),
                "a saved surcharge changed the finalist order");
        if (ref.adjudication_panel_horizon == 4) {
            require(before == after && paid.adjudication_panel_horizon == 4 &&
                    ref.adjudication_panel_draws <= paid.adjudication_panel_draws, "lost final comparison");
            longer += ref.adjudication_panel_draws < paid.adjudication_panel_draws;
        }
    }
    std::cout << "surcharges: cuts " << cuts << ", aliases " << projected << ", longer " << longer << '\n';
    require(cuts && projected && longer, "missing surcharge boundary cases");
}

void admission_cost() {
    const auto quote = [](bool reuse) {
        Quotes model{{Load::aligned}, reuse};
        Limits limits{96, 4, 8, 0, 25, 1, false, true, true, false};
        Report r;
        for (int i = 1; i <= 12; ++i) r.candidates.emplace_back(i, 120 - i);
        run(model, limits, 8, r);
        reconcile(r, 96);
        return r;
    };
    const auto a = quote(false), b = quote(true);
    require(a.contender_nodes_spent == 36 && b.contender_nodes_spent == 26, "lost a paid quotation");
    require(a.adjudication_finalists == 2 && b.adjudication_finalists == 2, "reuse widened admission");
    require(b.adjudication_panel_draws > a.adjudication_panel_draws, "savings did not reach final draws");
    require(a.winner() == b.winner(), "equivalent replies disagreed");
}

// Each booked lane gives a fixed quote for this job and date. A second
// quote uses the same rates unless it occupies the already selected lane.
// The adapter below has no rule data or world state from 1805.
struct LanePrices : Network {
    bool reuse;
    int billed[16]{}, annotated[16]{}, bound[16]{}, selected[16]{};
    auto checkpoint(Job& j) {
        return [this, id = j.id, before = billed[j.id]] { billed[id] = before; };
    }
    auto play(State s, const Job& j, Notes& note) {
        ++billed[j.id];
        return Network::play(s, j, note);
    }
    void note_reply(Job& j, Response, Counter) { ++annotated[j.id]; }
    void bind(Job& j, int, Response, Counter, int draw, Binding& actor) {
        ++bound[j.id];
        actor = draw + 1;
    }
    void finish(Job& j, Notes, Binding actor, bool) { selected[j.id] = actor; }
    auto counters(Response r, int cap, int& cursor, bool* cut) {
        return options(r, cap, cursor, cut);
    }
    struct ReplyPath {
        std::vector<Response> rates;
        int original{};
        auto responses(LanePrices&, State state, int base, int cap, int& cursor, bool* cut) {
            original = base;
            rates.clear();
            for (int i = 0; i < 4 && charge_node(cursor, cap, cut); ++i)
                rates.push_back({state, base - (state.job + state.draw + i) % 5, i});
            return rates;
        }
        auto leaves(LanePrices& m, State state, Response first, Counter c, int cap, int& cursor,
                    bool* cut, TerminalCost& cost) {
            std::vector<Response> out;
            for (int i = 0; i < 4; ++i) {
                const bool local = c.route == 0 && first.route != i;
                int fee{};
                if (m.reuse && local && i < static_cast<int>(rates.size()) && cost.reuse(cursor, cap)) {
                    const auto& paid = rates.at(i);
                    require(paid.state.draw == state.draw && paid.state.job == state.job, "stale quote");
                    fee = original - paid.score;
                } else {
                    if (!charge_node(cursor, cap, cut)) break;
                    fee = (state.job + state.draw + i) % 5 + (local ? 0 : 2);
                }
                out.push_back({state, c.score - fee, i});
            }
            return out;
        }
    };
};

void local_pricing() {
    int pending[5]{}, exact = 0, finished = 0;
    int guarded = 0, extended = 0, panels = 0;
    for (bool staged : {false, true}) for (int cap = 64; cap <= 108; ++cap) {
        for (int minimum : {0, 1}) {
            const auto decide = [&](bool reuse) {
                LanePrices net{{Load::shuffled}, reuse};
                Limits limits{cap, 4, 8, minimum, 25, 1, false, true, staged, false};
                limits.reject_unresolved = true;
                limits.probe_index = 4;
                Report r;
                for (int i = 0; i < (staged ? 11 : 8); ++i) r.candidates.emplace_back(i, 120 - i);
                run(net, limits, 8, r);
                reconcile(r, cap);
                for (const auto& j : r.candidates) if (!staged) {
                    int visits = 0, annotations = 0, bindings = 0, actor = 0, replies = 0;
                    int worst = std::numeric_limits<int>::max();
                    for (const auto& path : r.paths) {
                        const auto& a = path.attempt;
                        if (a.candidate != j.id || !a.complete) continue;
                        ++visits;
                        annotations += path.depth >= 3;
                        replies += path.choices.front() + path.choices.back();
                        if (path.depth >= 3 && a.value < worst) {
                            worst = a.value;
                            actor = a.draw + 1;
                            ++bindings;
                        }
                    }
                    require(net.billed[j.id] == visits && net.annotated[j.id] == annotations &&
                            net.bound[j.id] == bindings && net.selected[j.id] == actor &&
                            j.opponent_reply_coverage == replies && j.risk_support == visits,
                            "unfinished visit published metadata");
                }
                return r;
            };
            auto base = decide(false), result = decide(true);
            if (staged) {
                require(base.adjudication_finalists == result.adjudication_finalists &&
                        base.adjudication_panel_draws <= result.adjudication_panel_draws, "admission changed");
                for (auto& t : result.trials) if (t.phase == Phase::final_panel) panels += t.composed_leaves;
                continue;
            }
            require(result.paths.size() >= base.paths.size(), "lost an old visit");
            extended += result.paths.size() > base.paths.size();
            for (std::size_t i = 0; i < result.paths.size(); ++i) {
                const auto& v = result.paths[i];
                const auto& t = v.attempt;
                require(v.extension == (i >= base.paths.size()), "wrong reference boundary");
                if (!v.extension) continue;
                const int missing = v.choices[0] < 4 ? 2 :
                    v.choices[1] < 1 + Network{Load::shuffled}.diversions({t.draw, t.candidate}) ? 3 :
                    v.choices[2] < 4 ? 4 : 0;
                require(v.pending_layer == missing && t.complete == !missing, "prefix used as a full return");
                if (missing) {
                    require(i + 1 == result.paths.size() && t.after == t.limit, "retried unresolved draw");
                    ++pending[missing];
                } else {
                    ++finished;
                    exact += t.after == t.limit;
                }
            }
            for (std::size_t i = 0; i < base.paths.size(); ++i) {
                const auto& x = base.paths[i];
                const auto& y = result.paths[i];
                const auto& a = x.attempt;
                const auto& b = y.attempt;
                require(a.candidate == b.candidate && a.draw == b.draw, "changed planned exposure");
                if (a.after == cap) continue;
                if (a.limit < cap) guarded += b.composed_leaves;
                require(a.complete == b.complete && a.value == b.value && x.depth == y.depth &&
                        x.choices == y.choices && x.keys == y.keys && x.spent[2] == y.spent[2] + b.composed_leaves,
                        "lost paid evidence inside a slice");
            }
        }
    }
    require(guarded && extended && panels, "terminal composition never reached both search paths");
    require(pending[2] && pending[3] && pending[4] && exact && finished > exact, "extension coverage");
    TerminalCost local(true, true), ordinary, extra(false, true);
    int cursor = 96;
    require(!local.reuse(cursor, 96) && !ordinary.reuse(cursor, 96) &&
            extra.reuse(cursor, 96) && !extra.reuse(cursor, 95) && cursor == 96 && extra.hits() == 1,
            "reading paid terms consumed a transition");
}

void path_ownership() {
    for (bool staged : {false, true}) {
        for (int width : {2, 4, 7}) {
            DispatchLedger model{{Load::shuffled}};
            Limits limits{96, 4, 8, 0, 25, 1, false, true, staged, false};
            Report r;
            for (int i = 1; i <= width; ++i) r.candidates.emplace_back(i, 120 - i);
            run(model, limits, width, r);
            reconcile(r, 96);
            require(model.opened >= model.resumed && model.resumed > 1, "missing continuation scope");
            Network direct{model.load};
            Report plain;
            for (int i = 1; i <= width; ++i) plain.candidates.emplace_back(i, 120 - i);
            run(direct, limits, width, plain);
            same(plain, r);
        }
    }
}

} // namespace

int main(int argc, char**) {
    try {
        joint_streams();
        joint_admission();
        boundary(argc > 1);
        ordering(argc > 1);
        incomplete_reply();
        incomplete_panel();
        residual_draws();
        interrupted_draw();
        last_paid_quote();
        boundary_queries();
        constant_schedules();
        path_ownership();
        local_pricing();
        admission_cost();
        admission_after_sharing();
        common_surcharge();
        shared_bookings();
        first_sweep();
        small_ledgers();
        fixed_dispatch();
        extreme_quotes();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
