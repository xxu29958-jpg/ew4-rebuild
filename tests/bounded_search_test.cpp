// This executable intentionally links no game library.
#include "bounded_search.hpp"
#include <numeric>
#include <stdexcept>
#include <string>

namespace {
struct Root {
    int cost, benefit;
    int nodes_evaluated{}, root_visits{}, belief_draws{}, opponent_reply_coverage{}, panel_reply_cap{};
    int effective_visits{}, search_horizon{}, risk_support{}, allocator_stage_reached{};
    int base_score{}, expected_belief_score{}, worst_belief_score{}, total_score{};
};
struct Report {
    std::vector<Root> candidates;
    int nodes_evaluated{}, screen_nodes_spent{}, max_search_depth{}, contender_nodes_spent{}, final_nodes_spent{};
    int adjudication_panel_draws{}, adjudication_panel_horizon{}, adjudication_panel_reply_cap{};
    int adjudication_finalists{}, determinizations_used{}, expanded_nodes{}, chosen_candidate_id{-1};
    bool fell_back_to_local{};
    std::string adjudication_mode, fallback_reason;
};

// Select one affordable job under uncertain delay. A job costing more
// than the available credit is never simulated, even if very profitable.
struct Jobs {
    int credit;
    using State = int;
    using Binding = int;
    using Notes = int;
    using Screen = int;
    using Key = int;
    using Signature = int;
    struct Response { int result; };
    struct Counter { int result; };
    struct Score { int expected_val, worst_val, total_score; };
    bool legal(const Root& r) const { return r.cost <= credit; }
    int key(const Root& r) const { return r.cost; }
    int key(Response) const { return 0; }
    int key(Counter) const { return 0; }
    int signature(const Root& r) const { return r.cost; }
    int close_slot(const std::vector<Root>&, const std::vector<int>& pool, const std::vector<int>&,
                   std::size_t k) const { return pool.at(k); }
    int observed() const { return 0; }
    int draw(int state, int i) const { return state + i % 2; }
    std::pair<int,int> play(int state, Root& r, Notes&) const {
        if (!legal(r)) throw std::logic_error("ineligible root");
        return {state, r.benefit - state};
    }
    int screen(Root& r) const { return r.total_score = r.base_score = r.benefit; }
    void deepen(int cap, int& cursor, Screen&, Root&) const { if (cursor < cap) ++cursor; }
    std::vector<Response> responses(int, int base, int cap, int& cursor, bool*) const {
        if (cursor >= cap) throw std::logic_error("no budget for transition");
        ++cursor;
        return {{base - 2}};
    }
    Counter best(Response r, int cap, int& cursor, bool* truncated) const {
        if (cursor == cap) { if (truncated) *truncated = true; return {r.result}; }
        ++cursor;
        return {r.result + 1};
    }
    std::vector<Counter> counters(Response r, int cap, int& cursor) const {
        return {best(r, cap, cursor, nullptr)};
    }
    std::vector<Response> follow(Counter c, int cap, int& cursor, bool* trunc) const {
        return responses(0, c.result, cap, cursor, trunc);
    }
    int value(Response r) const { return r.result; }
    int value(Counter c) const { return c.result; }
    Score score(const Root&, const std::vector<int>& values) const {
        const int mean = std::accumulate(values.begin(), values.end(), 0) / static_cast<int>(values.size());
        return {mean, *std::min_element(values.begin(), values.end()), mean};
    }
    void rank(Root& r) const { r.total_score = r.expected_belief_score; }
    void begin(Root&) const {}
    void screened(Root&) const {}
    void bind(Root&, int, Response, Counter, int, Binding&) const {}
    void note_reply(Root&, Response, Counter) const {}
    void uncontested(Root&) const {}
    int notes(Screen) const { return 0; }
    void finish(Root&, Notes, Binding, bool) const {}
    void finish_screen(Root&, Screen) const {}
};
} // namespace

int main() {
    for (int budget : {24, 96, 128}) {
        ew4::search::Limits limits{budget, 4, 8, 0, 0, 0, false, true, false, false};
        ew4::search::schedule_crowded_pool(limits, 8);
        if (limits.staged != (budget == 96) || limits.max_node_budget != budget) return 5;
        if (limits.staged && limits.screen_mode != 1) return 6;
    }
    for (bool staged : {false, true}) for (int budget : {0, 1, 2, 7, 96}) for (int credit : {0, 2, 4}) {
        Report report;
        report.candidates = {{9, 999}, {2, 3}, {4, 40}};
        Jobs jobs{credit};
        ew4::search::Limits limits{budget, 1, 3, 0, 0, 0, false, true, staged, false};
        ew4::search::run(jobs, limits, 3, report);
        if (report.nodes_evaluated > budget || report.candidates[0].nodes_evaluated) return 1;
        if ((budget == 0 || !credit) != (report.chosen_candidate_id < 0)) return 2;
        if (credit == 2 && budget > 0 && report.chosen_candidate_id != 1) return 3;
        if (budget == 96 && credit == 4 && (report.chosen_candidate_id != 2 || report.max_search_depth < 3)) return 4;
    }
}
