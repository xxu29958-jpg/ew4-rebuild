#include "rules/battle_turn.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/trigger_effect.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace ew4::rules {
namespace {
RoundEventBatch process_events(CombatSnapshot& position, const CombatDefinitions& definitions,
                               BattleRulesContext& battle, BattleRandom& random) {
    RoundEventBatch result;
    for (auto& event : battle.events) {
        if (event.consumed || event.trigger_kind != 2 || event.condition_word != battle.round) continue;
        const auto end = std::find(event.country_name.begin(),event.country_name.end(),'\0');
        if (end == event.country_name.end()) throw std::invalid_argument("Unterminated round event country name");
        const std::string name(event.country_name.begin(),end);
        const auto country = std::find_if(position.countries.begin(),position.countries.end(),
            [&](const auto& entry) { return entry.second.name == name; });
        // This consumer supports morale 0..2 only. Capture/death also support
        // code 3; sharing that dispatch would incorrectly demoralize units here.
        if (event.effect == 5 || (event.effect >= 0 && event.effect <= 2 && country != position.countries.end())) {
            const int target_country = country == position.countries.end() ? -1 : country->first;
            (void)apply_trigger_effect(position,definitions,event,target_country,random);
        }
        event.consumed = true;
        result.consumed_events.push_back(event.id);
        if (definitions.dialogues.contains(event.dialogue_id)) {
            result.dialogue = event.dialogue_id;
            break;
        }
    }
    return result;
}

void validate_cursor(const CombatSnapshot& position, const BattleRulesContext& battle, const BattleTurnCursor& cursor) {
    validate_territory_order(position);
    if (battle.game_mode != 1 && battle.game_mode != 2 && battle.game_mode != 4) {
        throw std::invalid_argument("Battle turn scheduling supports offline modes 1, 2 and 4 only");
    }
    int ordinal = 0;
    for (const auto& [id,country] : position.countries) {
        (void)country;
        if (id != ordinal++) throw std::invalid_argument("Country keys must be contiguous record ordinals");
    }
    if (!position.countries.contains(cursor.current_country)) throw std::invalid_argument("No current country");
}

bool surviving_guest_nation(const CombatSnapshot& position, int country) {
    return CandidateDecision::built && position.city_industry && !position.guest_tiles.empty() &&
           position.countries.at(country).territory_order.empty() &&
           !country_is_defeated_unchecked(position, country);
}

void set_event_prompt(BattleTurnCursor& cursor, const RoundEventBatch& events) {
    cursor.quote.reset();
    cursor.eliminated_country.reset();
    cursor.dialogue = events.dialogue;
    cursor.prompt = events.dialogue ? TurnPrompt::dialogue : TurnPrompt::none;
}

BattleTurnAdvance start(CombatSnapshot& position, const CombatDefinitions& definitions,
                         BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random,
                         StrategyRandom* strategy_random) {
    BattleTurnAdvance result;
    // start() runs on a transactional copy. A one-time AI request must not become a
    // standing order or change the next review's search portfolio.
    const int country = cursor.current_country;
    if (definitions.ai_ablation.operator_trial.request_repair_funds(country)) {
        auto requests = plan_theater_repair_floors(position, definitions, battle, country);
        for (auto& [sector, floor] : requests)
            std::swap(position.countries.at(country).theater_directives.at(sector).budget_floor, floor);
        result.country_start = begin_country_turn(position, definitions, country, battle.round);
        // The country start replaces the snapshot. Reacquire directives after settlement.
        for (const auto& [sector, floor] : requests)
            position.countries.at(country).theater_directives.at(sector).budget_floor = floor;
    } else {
        result.country_start = begin_country_turn(position, definitions, country, battle.round);
    }
    if (uses_theater_diplomacy(position)) {
        // National review belongs to the incoming AI, independently of the
        // outgoing seat's tactical policy (including a delegated human turn).
        const CandidateDecision review(country, position.countries.at(country).ai_controlled &&
            (battle.game_mode == 1 || battle.game_mode == 2) && !battle.command_centers.empty());
        evaluate_theater_diplomacy(position, definitions, battle, country, strategy_random, nullptr);
        evaluate_national_honors(position, cursor.current_country, battle.round);
    }
    if (!position.countries.at(cursor.current_country).ai_controlled) {
        if (battle.game_mode == 4) {
            result.events = process_events(position,definitions,battle,random);
            set_event_prompt(cursor,result.events);
        } else {
            cursor.prompt = TurnPrompt::round_notice;
            cursor.dialogue.reset();
            cursor.quote.reset();
        }
    }
    return result;
}
} // namespace

RoundEventBatch process_round_events(CombatSnapshot& position, const CombatDefinitions& definitions,
                                    BattleRulesContext& battle, BattleRandom& random) {
    validate_territory_order(position);
    auto next = position;
    auto next_battle = battle;
    auto next_random = random;
    auto result = process_events(next,definitions,next_battle,next_random);
    position = std::move(next);
    battle = std::move(next_battle);
    random = next_random;
    return result;
}

std::optional<std::int32_t> next_elimination_notice(const CombatSnapshot& position) {
    for (const auto& [id, country] : position.countries) {
        if (country.relationship_group != 4 && !country.elimination_reported && country.territory_order.empty() &&
            !surviving_guest_nation(position, id)) return id;
    }
    return {};
}

void reconcile_guest_eliminations(CombatSnapshot& position, BattleTurnCursor& cursor) {
    if constexpr (!CandidateDecision::built) return;
    if (!position.city_industry || position.guest_tiles.empty()) return;
    for (auto& [id, country] : position.countries) {
        if (!country.elimination_reported || !surviving_guest_nation(position, id)) continue;
        country.elimination_reported = false;
        if (cursor.prompt == TurnPrompt::country_eliminated && cursor.eliminated_country == id) {
            cursor.prompt = TurnPrompt::none;
            cursor.eliminated_country.reset();
        }
    }
}

std::optional<std::int32_t> report_next_elimination(CombatSnapshot& position,
                                                  const BattleRulesContext& battle, bool instant) {
    validate_territory_order(position);
    if (const auto id = next_elimination_notice(position)) {
        auto& country = position.countries.at(*id);
        country.elimination_reported = true;
        if (!position.city_industry && battle.game_mode == 2 && !instant) {
            const auto player = std::find_if(position.countries.begin(),position.countries.end(),
                [](const auto& entry) { return !entry.second.ai_controlled; });
            if (player != position.countries.end() && country.relationship_group != player->second.relationship_group) {
                for (auto& [ally_id,ally] : position.countries) {
                    (void)ally_id;
                    if (ally.ai_controlled && ally.relationship_group == player->second.relationship_group) {
                        ally.income_multiplier = std::max(0.5f,ally.income_multiplier - 0.08f);
                    }
                }
            }
        }
        return id;
    }
    return {};
}

BattleTurnAdvance begin_battle_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                                    BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random,
                                    StrategyRandom* strategy_random) {
    validate_cursor(position,battle,cursor);
    if (battle.player_won || cursor.prompt != TurnPrompt::none) throw std::invalid_argument("Battle turn cannot begin while ended or awaiting presentation");
    auto next = position;
    auto next_battle = battle;
    auto next_cursor = cursor;
    auto next_random = random;
    auto next_strategy = strategy_random ? *strategy_random : StrategyRandom{};
    auto result = start(next,definitions,next_battle,next_cursor,next_random,
                        strategy_random ? &next_strategy : nullptr);
    position = std::move(next);
    battle = std::move(next_battle);
    cursor = next_cursor;
    random = next_random;
    if (strategy_random) *strategy_random = next_strategy;
    return result;
}

BattleTurnAdvance advance_battle_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                                      BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random,
                                      StrategyRandom* strategy_random) {
    validate_cursor(position,battle,cursor);
    if (battle.player_won || cursor.prompt != TurnPrompt::none) throw std::invalid_argument("Battle turn cannot advance while ended or awaiting presentation");
    if (position.player_sector >= 0 && !computer_turn(position, cursor.current_country)) {
        position.delegated_turn = true;
        return {};
    }
    auto next = position;
    auto next_battle = battle;
    auto next_cursor = cursor;
    auto next_random = random;
    auto next_strategy = strategy_random ? *strategy_random : StrategyRandom{};
    next.delegated_turn = false;
    finish_country_turn(next,definitions,next_cursor.current_country,next_random);
    const int count = static_cast<int>(next.countries.size());
    BattleTurnAdvance result;
    for (int attempt = 0; attempt < count; ++attempt) {
        ++next_cursor.current_country;
        if (next_cursor.current_country == count) {
            next_cursor.current_country = 0;
            next_battle.round = std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(next_battle.round) + 1u);
            result.round_advanced = true;
            if (refresh_battle_result(next, next_battle)) {
                (void)settle_hegemony_achievement(next, next_battle);
                break;
            }
        }
        if (!next.countries.at(next_cursor.current_country).elimination_reported) break;
    }
    if (!next_battle.player_won) {
        const bool wrapped = result.round_advanced;
        result = start(next,definitions,next_battle,next_cursor,next_random,
                       strategy_random ? &next_strategy : nullptr);
        result.round_advanced = wrapped;
    }
    position = std::move(next);
    battle = std::move(next_battle);
    cursor = next_cursor;
    random = next_random;
    if (strategy_random) *strategy_random = next_strategy;
    return result;
}

RoundEventBatch acknowledge_turn_prompt(CombatSnapshot& position, const CombatDefinitions& definitions,
                                        BattleRulesContext& battle, BattleTurnCursor& cursor, BattleRandom& random) {
    validate_cursor(position,battle,cursor);
    if (cursor.prompt == TurnPrompt::none) throw std::invalid_argument("No turn prompt to acknowledge");
    // SceneFailure closes only its notification. Unlike SceneTalk/round-turn,
    // it does not resume the round-event interpreter or advance a country.
    if (cursor.prompt == TurnPrompt::country_eliminated) {
        cursor.prompt = TurnPrompt::none;
        cursor.eliminated_country.reset();
        return {};
    }
    RoundEventBatch result;
    if (!battle.player_won) result = process_round_events(position,definitions,battle,random);
    set_event_prompt(cursor,result);
    return result;
}
} // namespace ew4::rules
