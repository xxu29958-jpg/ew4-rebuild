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
