#pragma once

#include "rules/ai_tactics.hpp"
#include <string_view>

namespace ew4::rules {
struct AttackResult;
struct JointDecisionTrace;
struct TheaterBeliefState;

// Per-call evidence. References expire when the synchronous callback returns.
struct PlanObservation {
    const char* source = "none";
    std::optional<FrontOrder> order;
    int anchor = -1;
    const char* planner_owner = "production_or_macro";
    bool sector_directive = false;
    std::span<const std::uint8_t> visible{};
    std::uint64_t vis_key = 0;
    std::optional<std::uint64_t> info_set_hash;

    void relief(const char* via, const TheaterDirective& directive, int tile) {
        FrontOrder front;
        front.mission = directive.mission;
        front.target = directive.target;
        front.sector = directive.sector;
        front.issued_round = directive.committed_round;
        front.reviewed_round = directive.reviewed_round;
        receive(via, &front, tile, true);
        planner_owner = "besieged_relief";
    }
    void receive(const char* via, const FrontOrder* actual, int tile, bool sector = false) {
        source = via;
        order = actual ? std::optional{*actual} : std::nullopt;
        anchor = tile;
        sector_directive = sector;
    }
};

struct OepDecisionTelemetry {
    int country = -1;
    int anchor_tile = -1;
    std::uint64_t anchor_unit_id = 0;
    int sector = -1;
    int directive_target = -1;
    FrontMission directive_mission = FrontMission::advance;
    float mission_weight = 0.0f;
    bool objective_in_cluster = false;
    bool anchor_is_assigned_reserve = false;
    const char* outcome = "none";
    int tier = 0;
    int cluster_friendlies = 0;
    int cluster_enemies = 0;
    int non_wait_actions = 0;
    int chosen_unit_tile = -1;
    std::uint64_t chosen_unit_id = 0;
    int baseline_score = 0;
    int best_ply1_score = 0;
    int best_ply2_delta = 0;
    int best_total_score = 0;
};

class DecisionObserver {
public:
    virtual ~DecisionObserver() = default;
    virtual void front_candidate(const CombatSnapshot&, int country, const FrontOrder& prior,
                                 const TheaterBeliefState*, std::span<const std::uint8_t>, FrontMission, int tile, int score,
                                 int own, int enemy, int proximity, bool within_range) = 0;
    virtual void national_review(const JointDecisionTrace&, const CombatSnapshot&) = 0;
    virtual void relief_moves(std::span<const int> destinations) = 0;
    virtual void routine_bypass() = 0;
    virtual void operator_event(int, std::string_view, std::int64_t) {}
    virtual void oep_decision(const OepDecisionTelemetry&) {}
    virtual void oep_candidate(int landing, int attack_target, bool wait, bool conditional) = 0;
    virtual void opportunity(const CombatSnapshot&, const CombatDefinitions&, int country,
                             const PlanObservation&, const std::optional<AiPlan>&) = 0;
    virtual void before_action(const CombatSnapshot&, int country, std::string_view kind, int from, int to) = 0;
    virtual void after_action(const CombatSnapshot&, bool applied, const AttackResult*) = 0;
};

// Only the host live replay installs a sink, on its own execution thread.
extern thread_local DecisionObserver* decision_observer;
// A counter-only audit need not enable the planner's detailed portfolio observer.
using OperatorEventSink = void (*)(int, std::string_view, std::int64_t);
inline thread_local OperatorEventSink operator_counter = nullptr;
inline void note_operator(int seat, std::string_view name, std::int64_t value = 1) {
    if (operator_counter) operator_counter(seat, name, value);
    if (decision_observer) decision_observer->operator_event(seat, name, value);
}
} // namespace ew4::rules
