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
    // Compare distinct, completed ties across the prefix boundary. An
    // earlier row cannot outrank a better semantic key or a one-point lead.
    for (int edge : {0, 1}) {
        Report r;
        r.candidates = {{4, 517 + edge}, {1, 517}, {9, 9999}};
        Jobs jobs{4};
        ew4::search::Limits cfg{2, 4, 2, 0, 0, 0, false, true, false, false};
        cfg.stable_roots = true;
        ew4::search::run(jobs, cfg, 1, r);
        if (r.chosen_candidate_id != 1 - edge || r.nodes_evaluated != 2 ||
            r.candidates.back().nodes_evaluated) return 14;
    }
    // With no budget left after screening this isolates adjudication. With
    // more budget, also check progressive widening and the visited set.
    for (int budget : {6, 7, 8, 16, 95, 96}) {
        for (int n : {6, 7, 8}) {
            auto run = [&](bool reverse_prefix, bool reverse_tail, int edge) {
                Report r;
                for (int i = 1; i <= n; ++i) r.candidates.push_back({i, 50 + (i == 2 ? edge : 0)});
                auto split = r.candidates.begin() + (n - 2);
                if (reverse_prefix) std::reverse(r.candidates.begin(), split);
                if (reverse_tail) std::reverse(split, r.candidates.end());
                Jobs jobs{n};
                ew4::search::Limits cfg{budget, 4, n, 0, 25, 0, false, true, false, false};
                cfg.stable_roots = true;
                ew4::search::run(jobs, cfg, n - 2, r);
                return r;
            };
            for (int edge : {0, 1}) {
                const auto a = run(false, false, edge);
                const int winner = a.candidates.at(a.chosen_candidate_id).cost;
                if (budget == n && winner != 1 + edge) return 11;
                for (int change : {1, 2, 3}) {
                    const auto b = run((change & 1) != 0, (change & 2) != 0, edge);
                    if (b.nodes_evaluated > budget || b.nodes_evaluated != a.nodes_evaluated ||
                        b.candidates.at(b.chosen_candidate_id).cost != winner) return 12;
                    for (const auto& c : b.candidates) {
                        const auto& ref = a.candidates.at(c.cost - 1);
                        if (c.nodes_evaluated != ref.nodes_evaluated || c.root_visits != ref.root_visits ||
                            c.total_score != ref.total_score) return 13;
                    }
                }
            }
        }
    }
    // Eight ordinary jobs compete for five screens plus a close sixth.
    // Strong and borderline additions must earn their place. A screened-out
    // addition costs one node and cannot change any other evaluation.
    auto screen_jobs = [](int extra, int position) {
        Report r;
        for (int cost = 1; cost <= 8; ++cost) r.candidates.push_back({cost, 200 - 10 * cost});
        Jobs jobs{9};
        ew4::search::Limits limits{96, 4, 8, 0, 25, 0, false, true, false, false};
        ew4::search::schedule_crowded_pool(limits, 8);
        if (extra) {
            r.candidates.insert(r.candidates.begin() + position, Root{9, extra});
            limits.probe_index = position;
        }
        ew4::search::run(jobs, limits, r.candidates.size(), r);
        return r;
    };
    const auto ordinary = screen_jobs(0, 0);
    if (ordinary.candidates[5].allocator_stage_reached != 2 ||
        ordinary.candidates[2].allocator_stage_reached != 3) return 7;
    for (int position : {0, 4, 8}) for (int extra : {1, 156, 230}) {
        const auto with = screen_jobs(extra, position);
        const auto& probe = with.candidates[position];
        const int expected_stage = extra == 1 ? 1 : extra == 156 ? 2 : 3;
        if (probe.allocator_stage_reached != expected_stage || with.nodes_evaluated > 96 ||
            (with.chosen_candidate_id == position) != (extra == 230)) return 8;
        for (int i = 0; i < 8; ++i) {
            const auto& a = ordinary.candidates[i];
            const auto& b = with.candidates[i + (i >= position)];
            if (a.allocator_stage_reached > b.allocator_stage_reached) return 9;
            if (extra == 1 && (a.nodes_evaluated != b.nodes_evaluated || a.total_score != b.total_score ||
                               a.root_visits != b.root_visits)) return 10;
        }
    }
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
