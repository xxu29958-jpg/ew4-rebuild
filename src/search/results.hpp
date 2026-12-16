#pragma once

#include "continuation.hpp"

#include <array>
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
    Adjudication adjudicated{};
};

// A score or transition can sometimes be assembled from already paid effects.
// Local caps reserve work for later visits. Count a hit against such a cap
// until the scheduler closes the visit, but never bill it as a transition.
class ReuseCost {
    bool reserved_;
    bool at_limit_;
    int hits_ = 0;

public:
    // A new, unreserved visit can finish reading its own paid evidence
    // exactly at the cap. This never authorizes a new transition.
    explicit ReuseCost(bool reserved = false, bool finish_reads = false)
        : reserved_(reserved), at_limit_(finish_reads && !reserved) {}
    bool can_read(int cursor, int limit) const { return cursor < limit || (at_limit_ && cursor == limit); }
    int hits() const { return hits_; }
    bool reuse(int& cursor, int limit) {
        if (!can_read(cursor, limit)) return false;
        if (reserved_) ++cursor;
        ++hits_;
        return true;
    }
};

using TerminalCost = ReuseCost;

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
    // Earlier producer of a complete result in this exact panel, or -1.
    int shared_from = -1;
    int composed_leaves = 0; // Ordered reads of previously paid local effects.
    int reused_steps = 0;    // Local response transitions read during this attempt, separate from leaves.
};

// Optional detail for a tree attempt. A valid return may use only a
// prefix of the replies. Reaching a cap alone does not prove truncation.
// Costs exclude the one opening transition. Counts describe the choices
// returned by the adapter, including free options. Keys are local tree
// keys only, meaningful through depth-1 and not global action identities.
struct TreeVisit {
    Trial attempt;
    int depth;
    std::array<int, 3> spent, choices, keys;
    bool reply_cut; // Opening used the cap or the first response scan reported a cutoff.
    bool extension = false; // Additional visit made possible by earlier savings.
    int pending_layer = 0; // First incomplete selector in an extension, or 0.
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
