#pragma once

#include <string>
#include <vector>

namespace ew4::search {

// Shared result fields. A game owns the proposal, its authorization and any
// binding to the real state. None of those belong in a search result.
struct Assessment {
    bool operator==(const Assessment&) const = default;
    int nodes_evaluated = 0;
    int root_visits = 0;
    int belief_draws = 0;
    int opponent_reply_coverage = 0;
    int panel_reply_cap = 0;
    int effective_visits = 0;
    int search_horizon = 0;
    int risk_support = 0;
    int allocator_stage_reached = 0;
    int base_score = 0;
    int total_score = 0;
    int expected_belief_score = 0;
    int worst_belief_score = 0;

    void reset_assessment() { *this = {}; }
};

template<class Candidate>
struct SearchRecord {
    bool operator==(const SearchRecord&) const = default;
    std::vector<Candidate> candidates{};
    int chosen_candidate_id = -1;
    int nodes_evaluated = 0;
    bool fell_back_to_local = false;
    std::string fallback_reason{};
    int determinizations_used = 1;
    int expanded_nodes = 0;
    int max_search_depth = 0;
    std::string adjudication_mode{};
    int adjudication_panel_draws = 0;
    int adjudication_panel_horizon = 0;
    int adjudication_panel_reply_cap = 0;
    int adjudication_finalists = 0;
    int screen_nodes_spent = 0;
    int contender_nodes_spent = 0;
    int final_nodes_spent = 0;
};

// Optional per-call observation. A completed trial can still be excluded
// when a peer runs out of budget. Panel completion and final adjudication
// are separate facts. The default SearchRecord stores no event stream.
enum class Phase { screen, branch, tree, contender, final_panel };

struct Trial {
    Phase phase;
    int candidate, draw;
    int before, after, limit;
    int reused_depth;
    int value;
    bool complete;
};

struct Panel {
    Phase phase;
    int draw, size;
    bool complete;
};

// A domain that annotates a proposal during play can supply a cheap
// restore operation. Ordinary const transitions require no snapshot.
template<class Model, class Candidate>
auto trial_checkpoint(Model& model, Candidate& candidate) {
    if constexpr (requires { model.checkpoint(candidate); }) return model.checkpoint(candidate);
    else return [] {};
}

template<class Report, class Event>
void record_event(Report& report, const Event& event) {
    if constexpr (requires { report.record(event); }) report.record(event);
}

} // namespace ew4::search
