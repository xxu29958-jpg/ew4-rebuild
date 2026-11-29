#pragma once
#include "rules/ai_execution.hpp"
#include "rules/theater_surge_entry.hpp"

namespace ew4::rules {
struct PlanObservation;
std::optional<AiPlan> plan_surge_continuation(const SurgeBoard&, AiSearchBounds, PlanObservation*);
std::optional<EntryGuard> restored_entry_guard(const CombatSnapshot&, int round, const AiCommand&);
void finish_surge_attack(CombatSnapshot&, const CombatDefinitions&, int round, int country,
                         std::uint64_t actor, int target);
void retire_surge(CombatSnapshot&, const SurgeIntent&);
} // namespace ew4::rules
