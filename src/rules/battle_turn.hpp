#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/country_turn.hpp"
#include "rules/commander_quote.hpp"
#include "rules/strategy_random.hpp"

namespace ew4::rules {

struct RoundEventBatch {
    std::vector<std::int32_t> consumed_events{};
    // A definition stops this batch even if its speaker/UI cannot be shown.
    // The caller resumes only after the presentation has been acknowledged.
    std::optional<std::int32_t> dialogue{};
};

RoundEventBatch process_round_events(CombatSnapshot& position, const CombatDefinitions& definitions,
                                    BattleRulesContext& battle, BattleRandom& random);

// An empty home roster may still have formations under its command abroad.
std::optional<std::int32_t> next_elimination_notice(const CombatSnapshot& position);

// One notification per update, in country record order. The normal animated
// conquest update adjusts allied AI income; the original instant loop does not.
std::optional<std::int32_t> report_next_elimination(CombatSnapshot& position,
                                                  const BattleRulesContext& battle, bool instant);

enum class TurnPrompt { none, round_notice, dialogue, country_eliminated, commander_quote };
struct BattleTurnCursor {
    bool operator==(const BattleTurnCursor&) const = default;
    std::int32_t current_country = -1; // Record ordinal, not relationship group.
    TurnPrompt prompt = TurnPrompt::none;
    std::optional<std::int32_t> dialogue{};
    std::optional<std::int32_t> eliminated_country{};
    std::optional<CommanderQuoteRequest> quote{};
};
// Called after validating a legacy battle or an embedded career battle.
void reconcile_guest_eliminations(CombatSnapshot& position, BattleTurnCursor& cursor);

struct BattleTurnAdvance {
    bool round_advanced = false;
    std::optional<CountryTurnStart> country_start{};
    RoundEventBatch events{};
};

// Offline modes 1, 2 and 4. These reuse the authoritative country endpoints.
// UI focus/animation, AI decisions, save writing and multiplayer remain separate.
BattleTurnAdvance begin_battle_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                                    BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random,
                                    StrategyRandom* strategy_random = nullptr);
BattleTurnAdvance advance_battle_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                                      BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random,
                                      StrategyRandom* strategy_random = nullptr);
RoundEventBatch acknowledge_turn_prompt(CombatSnapshot& position, const CombatDefinitions& definitions,
                                        BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random);

} // namespace ew4::rules
