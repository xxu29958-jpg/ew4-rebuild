#pragma once

#include "rules/ai_plan.hpp"
#include "rules/attack_action.hpp"
#include "rules/battle_turn.hpp"
#include "rules/card_action.hpp"
#include "rules/movement_action.hpp"

#include <variant>

namespace ew4::rules {

struct JointDecisionTrace;

enum class AiCommandKind { move = 1, attack = 3, card = 4, commander = 9, steady_attack = 10, manufacture = 11, dispatch = 12, trade = 13, reform = 15, repair = 17 };
struct AiCommand {
    bool operator==(const AiCommand&) const = default;
    AiCommandKind kind;
    int country;
    int card = -1;
    int source = -1;
    int target = -1;
    int offer = 0;
    bool instant = false;
    std::optional<EntryGuard> entry_guard{};
};
struct AiFollowup {
    bool operator==(const AiFollowup&) const = default;
    AiCommandKind kind;
    int card = -1;
    int source = -1;
    int target = -1;
    std::uint64_t expected_unit = 0;
};
struct AiExecutionState {
    bool operator==(const AiExecutionState&) const = default;
    // Original non-instant command queue, awaiting animation/presentation.
    // Settlement is a rule operation; UI never writes the owned board itself.
    std::optional<AiCommand> submitted{};
    std::optional<AiFollowup> followup{};
};
struct CommanderPurchaseResult {
    bool purchased;
};
struct SupplyResult { bool accepted; };
using AiActionResult = std::variant<MovementResult, AttackResult, CardPurchaseResult, CommanderPurchaseResult, SupplyResult>;
struct AiCommandResult {
    AiCommand command;
    AiActionResult action;
};
enum class AiTickStatus {
    inactive,
    awaiting_prompt,
    awaiting_command,
    submitted,
    followup_scheduled,
    executed,
    waited,
    country_advanced
};
struct AiTickResult {
    AiTickStatus status = AiTickStatus::inactive;
    bool continue_ai = false;
    std::optional<AiPlan> plan{};
    std::optional<AiCommandResult> action{};
    std::optional<BattleTurnAdvance> turn{};
};

// One original outer AI update. Instant mode settles its command now; normal
// mode queues it and will not plan again until settle_ai_command completes.
// Reuses the authoritative action and country/round consumers. Offline only.
AiTickResult advance_ai_tick(CombatSnapshot &position, const CombatDefinitions &definitions,
                             BattleRulesContext &battle, BattleTurnCursor &cursor, HeadquartersState &headquarters,
                             AiExecutionState &execution, AiSearchBounds bounds, BattleRandom &battle_random,
                             PlatformRandom &platform_random, bool instant, AiPolicy policy = AiPolicy::classic,
                             StrategyRandom *strategy_random = nullptr, JointDecisionTrace *decision = nullptr);

AiCommandResult settle_ai_command(CombatSnapshot &position, const CombatDefinitions &definitions,
                                  BattleRulesContext &battle, const BattleTurnCursor &cursor,
                                  HeadquartersState &headquarters, AiExecutionState &execution,
                                  BattleRandom &battle_random, PlatformRandom &platform_random,
                                  AiPolicy policy = AiPolicy::classic);

} // namespace ew4::rules
