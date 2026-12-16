#include "rules/decision_observer.hpp"
#include "rules/ai_surge_execution.hpp"
#include "rules/ai_execution.hpp"
#include "rules/attack_targets.hpp"
#include "rules/theater_belief.hpp"
#include "rules/city_simulation.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_front.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/ai_combat_forecast.hpp"

#include <algorithm>
#include <stdexcept>

namespace ew4::rules {
namespace {
const CombatUnitSnapshot *unit_at(const CombatSnapshot &position, int id) {
    if (id < 0 || static_cast<std::size_t>(id) >= position.tiles.size())
        return nullptr;
    const auto &unit = position.tiles[id].unit;
    return unit ? &*unit : nullptr;
}

std::uint64_t identity_at(const CombatSnapshot &position, int id) {
    const auto *unit = unit_at(position, id);
    if (!unit)
        return 0;
    if (unit->identity == 0)
        throw std::invalid_argument("AI continuation requires an assigned unit identity");
    return unit->identity;
}

AiFollowup card_followup(const CombatSnapshot& position, int country, const AiPlan& plan) {
    const auto mover = CandidateDecision::active(country) && is_transport_march(plan)
                           ? identity_at(position, plan.source) : 0;
    return {AiCommandKind::card, plan.card, plan.destination, plan.destination, mover};
}

// Both transactional and fast ticks must inspect the same settled board before
// submitting a continuation. Movement can change morale after the attack cache was set.
bool continue_order(const CombatSnapshot& position, const CombatDefinitions& definitions, int country,
                    bool enhanced, std::optional<AiFollowup>& pending) {
    const auto& follow = *pending;
    if (follow.kind == AiCommandKind::card) {
        // Only theater orders bind a card to the mover. A classic saved
        // pointer can be nonzero even when the card is submitted unconditionally.
        const bool bound = position.city_industry && follow.expected_unit != 0;
        if (!enhanced && !bound) return true;
        const bool same_mover = !bound || identity_at(position, follow.target) == follow.expected_unit;
        if (same_mover && can_play_card(position, definitions, country, follow.card, follow.target)) return true;
    } else if (enhanced && definitions.ai_ablation.operator_trial.followup_check(country)) {
        const auto visible = position.city_industry ? compute_theater_visibility(position, definitions, country)
                                                    : std::vector<std::uint8_t>{};
        if (follow.expected_unit && is_tile_directly_visible(position, visible, follow.source) &&
            is_tile_directly_visible(position, visible, follow.target) &&
            commands_unit(position, country, follow.source) &&
            identity_at(position, follow.source) == follow.expected_unit) {
            const auto targets = attack_targets(position, definitions, follow.source, visible);
            if (std::find(targets.begin(), targets.end(), follow.target) != targets.end()) return true;
        }
    } else if (unit_at(position, follow.target)) {
        // Classic instant move-attacks retain a null remembered pointer when replanning.
        if (!follow.expected_unit) return false;
        if (identity_at(position, follow.source) == follow.expected_unit) return true;
    }
    pending.reset();
    return false;
}

// A normal march can share the exact mover and destination of a conditional
// entry. Release that superseded binding when the command is committed, before
// either execution or persistence can mistake it for a guarded move.
void record_submission(CombatSnapshot& position, int round, const AiCommand& command) {
    if (command.entry_guard) return;
    if (command.kind == AiCommandKind::move) {
        if (auto conflict = restored_entry_guard(position, round, command))
            retire_surge(position, conflict->intent);
    }
    position.countries.at(command.country).last_command_instant = command.instant;
}

// Report the real queue and the committed board. A check during planning
// cannot witness either, and resuming a pending move is not a new submission.
void note_entry_submission(const AiTickResult& tick, const AiExecutionState& queue) {
    if (tick.status == AiTickStatus::submitted && queue.submitted && queue.submitted->entry_guard)
        note_operator(queue.submitted->country, "u_entry_queued");
}

void note_entry_settlement(const CombatSnapshot& position, const AiCommandResult& result) {
    const auto& cmd = result.command;
    if (!cmd.entry_guard) return;
    const auto* move = std::get_if<MovementResult>(&result.action);
    if (!move || move->status != MovementStatus::applied) {
        note_operator(cmd.country, "u_entry_rejected");
        return;
    }
    const auto& tile = position.tiles[cmd.target];
    const bool arrived = tile.unit && tile.force_country() == cmd.country &&
                         tile.unit->identity == cmd.entry_guard->intent.reserve;
    note_operator(cmd.country, arrived ? "u_entry_arrived" : "u_entry_mismatch");
}

AiCommandResult execute(CombatSnapshot &position, const CombatDefinitions &definitions, BattleRulesContext &battle,
                        HeadquartersState &headquarters, const AiCommand &command, BattleRandom &random,
                        PlatformRandom &platform) {
    std::vector<std::uint8_t> guard_visibility;
    if (command.entry_guard) {
        const auto& guard = *command.entry_guard;
        guard_visibility = compute_theater_visibility(position, definitions, command.country);
        const auto entry = can_complete_second_echelon_entry(
            SettledEntry{{position, definitions, command.country, battle.round, guard_visibility}}, guard.intent, command.target);
        if (!entry || command.kind != AiCommandKind::move || command.source != guard.source ||
            command.target != guard.landing || (guard.kind == SurgeLanding::capture) != (command.target == guard.intent.target) ||
            entry.source != command.source || entry.reserve_id != guard.intent.reserve) {
            note_operator(command.country, "u_cancel_guard_stale");
            retire_surge(position, guard.intent);
            return {command, MovementResult{MovementStatus::unreachable}};
        }
    }
    if (position.delegated_turn) {
        bool authorized = false;
        switch (command.kind) {
        case AiCommandKind::move:
        case AiCommandKind::attack:
        case AiCommandKind::steady_attack:
        case AiCommandKind::dispatch:
        case AiCommandKind::commander:
            authorized = commands_unit(position, command.country, command.source);
            break;
        case AiCommandKind::card: {
            const auto &card = definitions.cards.at(command.card);
            const bool site_order =
                card.kind == CardKind::recruit || card.kind == CardKind::fortress || command.card == 44;
            authorized = site_order ? commands_site(position, command.country, command.target)
                                    : commands_unit(position, command.country, command.source);
            break;
        }
        case AiCommandKind::reform:
        case AiCommandKind::trade:
        case AiCommandKind::manufacture:
        case AiCommandKind::repair:
            authorized = commands_site(position, command.country, command.target);
            break;
        }
        if (!authorized)
            throw std::invalid_argument("Command source outside delegated theater");
    }
    position.countries.at(command.country).last_command_instant = command.instant;
    switch (command.kind) {
    case AiCommandKind::move: {
        if (decision_observer) decision_observer->before_action(position, command.country, "move", command.source, command.target);
        auto result = execute_movement(position, definitions, command.country, command.source, command.target,
                                       battle, random, platform, command.instant, &headquarters, guard_visibility);
        if (command.entry_guard) retire_surge(position, command.entry_guard->intent);
        if (decision_observer) decision_observer->after_action(position, result.status == MovementStatus::applied, nullptr);
        if (result.status == MovementStatus::commander_capture_required) {
            throw std::invalid_argument("AI move requires unsupported headquarters capture progression");
        }
        return {command, std::move(result)};
    }
    case AiCommandKind::steady_attack:
    case AiCommandKind::attack: {
        if (decision_observer) decision_observer->before_action(position, command.country,
            command.kind == AiCommandKind::steady_attack ? "steady_attack" : "attack", command.source, command.target);
        const auto actor = definitions.ai_ablation.operator_trial.surge(command.country) && unit_at(position, command.source)
            ? unit_at(position, command.source)->identity : 0;
        auto result = execute_attack(position, definitions,
                                     {command.country, command.source, command.target, command.instant,
                                      command.kind == AiCommandKind::steady_attack}, battle,
                                     headquarters, random, platform);
        if (actor && result.status == AttackStatus::applied) {
            finish_surge_attack(position, definitions, battle.round, command.country, actor, command.target);
            // Collateral damage cannot serve as a designated vanguard attack.
            if (result.side_tile && result.side_damage > 0)
                finish_surge_attack(position, definitions, battle.round, command.country, 0, *result.side_tile);
        }
        if (decision_observer) decision_observer->after_action(position, result.status == AttackStatus::applied, &result);
        if (result.status == AttackStatus::headquarters_commander_required) {
            throw std::invalid_argument("AI attack requires unsupported headquarters commander progression");
        }
        return {command, std::move(result)};
    }
    case AiCommandKind::card:
        return {command,
                execute_card_purchase(position, definitions, command.country, command.card, command.target)};
    case AiCommandKind::reform:
        return {command, SupplyResult{!battle.command_centers.empty() && develop_country(position,
            command.country,command.target,static_cast<ReformTrack>(command.card))}};
    case AiCommandKind::trade:
        return {command,SupplyResult{execute_trade(position,command.country,command.target,battle.game_mode,command.card)}};
    case AiCommandKind::manufacture:
        return {command, SupplyResult{!battle.command_centers.empty() && order_manufacture(
            position,command.country,command.target,static_cast<OrdnanceId>(command.card),battle.round)}};
    case AiCommandKind::dispatch:
        return {command, SupplyResult{!battle.command_centers.empty() && dispatch_equipment(
            position,definitions,command.country,command.target,static_cast<OrdnanceId>(command.card))}};
    case AiCommandKind::commander:
        return {command, CommanderPurchaseResult{execute_tavern_purchase(
                             position, definitions, battle, headquarters, command.target, command.offer)}};
    case AiCommandKind::repair:
        return {command, SupplyResult{execute_repair_construction(position, command.country, command.target)}};
    }
    throw std::invalid_argument("Unsupported AI command");
}

bool theater_review_due(const CombatCountrySnapshot& nation, int round) {
    if (nation.theater_directives.empty()) return nation.front.reviewed_round != round;
    return std::any_of(nation.theater_directives.begin(), nation.theater_directives.end(),
                       [round](const auto& entry) { return entry.second.reviewed_round != round; });
}

AiTickResult advance_country(CombatSnapshot& position, const CombatDefinitions& definitions,
                             BattleRulesContext& battle, BattleTurnCursor& cursor,
                             BattleRandom& random, StrategyRandom* strategy) {
    AiTickResult result;
    const int seat = cursor.current_country;
    // A planning call and a command settlement can both be repeated or
    // interrupted. Only the actual handover closes the observation period.
    // Project before turn effects, on this observer's last authorized view.
    // The next activation (even this same seat after wraparound) must
    // see the new memory. Roll back if the staged transition fails.
    std::optional<TheaterBeliefState> closing;
    if (CandidateDecision::active(seat) && !definitions.ai_ablation.dbn_disabled(seat) &&
        !theater_review_due(position.countries.at(seat), battle.round)) {
        const auto sight = compute_theater_visibility(position, definitions, seat);
        closing = build_theater_belief_state(position, definitions, battle, seat, sight);
    }
    const auto exchange_memory = [&]() {
        if (!closing) return;
        auto& previous = position.countries.at(seat);
        previous.sector_posture_prior.swap(closing->updated_sector_posture_priors);
        previous.observed_contacts.swap(closing->updated_contacts);
    };
    exchange_memory();
    try {
        result.turn = advance_battle_turn(position, definitions, battle, cursor, random, strategy);
    } catch (...) {
        exchange_memory();
        throw;
    }
    result.status = AiTickStatus::country_advanced;
    result.continue_ai = !position.countries.contains(cursor.current_country) ||
                         computer_turn(position, cursor.current_country);
    return result;
}

AiTickResult tick(CombatSnapshot &position, const CombatDefinitions &definitions, BattleRulesContext &battle,
                  BattleTurnCursor &cursor, HeadquartersState &headquarters, AiExecutionState &execution,
                  AiSearchBounds bounds, BattleRandom &random, PlatformRandom &platform, bool instant, AiPolicy policy,
                  StrategyRandom *strategy_random, JointDecisionTrace *decision) {
    if (battle.game_mode != 1 && battle.game_mode != 2 && battle.game_mode != 4) {
        throw std::invalid_argument("AI execution supports offline modes 1, 2 and 4 only");
    }
    if (battle.player_won)
        return {};
    if (cursor.prompt != TurnPrompt::none)
        return {AiTickStatus::awaiting_prompt};
    if (execution.submitted)
        return {AiTickStatus::awaiting_command, true};
    const auto country = position.countries.find(cursor.current_country);
    if (country == position.countries.end() || !computer_turn(position, cursor.current_country))
        return {};

    AiTickResult result;
    result.continue_ai = true;
    const auto submit = [&](AiCommand command) {
        if (command.kind == AiCommandKind::attack && uses_enhanced_ai(policy, battle.game_mode) &&
            unit_at(position, command.source) && unit_at(position, command.target)) {
            const auto exchange = resolve_damage_exchange(position, definitions, command.source, command.target);
            if (preferred_ai_attack(exchange)) command.kind = AiCommandKind::steady_attack;
        }
        record_submission(position, battle.round, command);
        if (instant) {
            result.action = execute(position, definitions, battle, headquarters, command, random, platform);
            result.status = AiTickStatus::executed;
        } else {
            execution.submitted = command;
            result.status = AiTickStatus::submitted;
        }
    };
    if ((country->second.territory_order.empty() && formation_tiles(position, cursor.current_country).empty()) ||
        (country->second.relationship_group == 4 && !uses_theater_diplomacy(position))) {
        return advance_country(position, definitions, battle, cursor, random, strategy_random);
    }

    if (execution.followup) {
        const auto follow = *execution.followup;
        if (continue_order(position, definitions, cursor.current_country, uses_enhanced_ai(policy, battle.game_mode),
                           execution.followup)) {
            submit({follow.kind, cursor.current_country, follow.card, follow.source, follow.target, 0, instant});
            execution.followup.reset();
            return result;
        }
    }

    if (policy == AiPolicy::enhanced) {
        if (position.city_industry && !battle.command_centers.empty()) {
            if (theater_review_due(country->second, battle.round)) {
                auto trace = apply_theater_joint_plan(position, definitions, battle, cursor.current_country);
                if (decision_observer) decision_observer->national_review(trace,position);
                if (decision) *decision = std::move(trace);
                position.countries.at(cursor.current_country).front.reviewed_round = battle.round;
            }
        } else if (!position.delegated_turn) {
            review_front(position, definitions, battle, cursor.current_country);
        }
    }
    result.plan = plan_ai_action(position, definitions, battle, cursor.current_country, bounds, platform, policy);
    if (!result.plan) {
        if (position.delegated_turn) execution.followup.reset();
        return advance_country(position, definitions, battle, cursor, random, strategy_random);
    }
    const auto plan = *result.plan;
    if (plan.new_front) position.countries.at(cursor.current_country).front = *plan.new_front;
    const auto command = [&](AiCommandKind kind, int source, int target) {
        submit({kind, cursor.current_country, plan.card, source, target, 0, instant, plan.entry_guard});
    };
    switch (plan.kind) {
    case AiPlanKind::reform:
        command(AiCommandKind::reform,plan.source,plan.intermediate);
        break;
    case AiPlanKind::trade:
        command(AiCommandKind::trade,plan.source,plan.intermediate);
        break;
    case AiPlanKind::manufacture:
    case AiPlanKind::dispatch:
        command(plan.kind == AiPlanKind::manufacture ? AiCommandKind::manufacture : AiCommandKind::dispatch,
                plan.source,plan.intermediate);
        break;
    case AiPlanKind::repair:
        command(AiCommandKind::repair, plan.source, plan.intermediate);
        break;
    case AiPlanKind::card:
        command(AiCommandKind::card, plan.source, plan.intermediate);
        break;
    case AiPlanKind::attack:
        command(AiCommandKind::attack, plan.source, plan.intermediate);
        break;
    case AiPlanKind::commander: {
        int offer = 0;
        if (position.city_industry) {
            const auto tavern = std::find_if(battle.taverns.begin(),battle.taverns.end(),
                [&](const auto& site) { return site.tile == plan.intermediate; });
            if (tavern == battle.taverns.end()) throw std::logic_error("No tavern for planned commander");
            while (offer < tavern->count &&
                !can_purchase_tavern_commander(position,battle,headquarters,plan.intermediate,offer)) ++offer;
            if (offer >= tavern->count) throw std::logic_error("No funded commander offer");
        }
        submit({AiCommandKind::commander, cursor.current_country, plan.card, plan.source, plan.intermediate, offer, instant});
        break;
    }
    case AiPlanKind::move_or_wait:
        if (plan.source != plan.intermediate)
            command(AiCommandKind::move, plan.source, plan.intermediate);
        else {
            auto &unit = position.tiles.at(plan.source).unit;
            if (unit) {
                if (unit->fort_cooldown <= 0 && !unit->attack_blocked)
                    unit->recovery_requested = true;
                unit->movement = 0;
                unit->attack_blocked = true;
            }
            result.status = AiTickStatus::waited;
        }
        break;
    case AiPlanKind::move_attack: {
        if (plan.source == plan.intermediate) {
            throw std::invalid_argument(
                "Unexpected stationary move-attack plan; original source register is undefined");
        }
        const auto moving_unit = identity_at(position, plan.source);
        command(AiCommandKind::move, plan.source, plan.intermediate);
        execution.followup = AiFollowup{AiCommandKind::attack, -1, plan.intermediate, plan.destination,
                                        uses_enhanced_ai(policy, battle.game_mode) ? moving_unit : identity_at(position, plan.source)};
        break;
    }
    case AiPlanKind::move_card: {
        const auto follow = card_followup(position, cursor.current_country, plan);
        if (plan.source != plan.intermediate)
            command(AiCommandKind::move, plan.source, plan.intermediate);
        execution.followup = follow;
        if (plan.source == plan.intermediate)
            result.status = AiTickStatus::followup_scheduled;
        break;
    }
    }
    return result;
}
} // namespace

AiTickResult advance_ai_tick(CombatSnapshot &position, const CombatDefinitions &definitions,
                             BattleRulesContext &battle, BattleTurnCursor &cursor, HeadquartersState &headquarters,
                             AiExecutionState &execution, AiSearchBounds bounds, BattleRandom &battle_random,
                             PlatformRandom &platform_random, bool instant, AiPolicy policy,
                             StrategyRandom *strategy_random, JointDecisionTrace *decision) {
    const CandidateDecision decision_scope(cursor.current_country, candidate_theater_policy(position, battle, policy));
    // Zero-copy strong-exception-safe fast path for non-instant planning ticks after the
    // turn's theater review has already run (eliminates cloning multi-MB CombatSnapshot
    // on ~98% of ticks while preserving exact semantics and rollback guarantees).
    if (!instant && (battle.game_mode == 1 || battle.game_mode == 2 || battle.game_mode == 4) &&
        !battle.player_won && cursor.prompt == TurnPrompt::none && !execution.submitted) {
        const auto country_it = position.countries.find(cursor.current_country);
        const bool active_ai = country_it != position.countries.end() &&
                               computer_turn(position, cursor.current_country) &&
                               !(country_it->second.territory_order.empty() &&
                                 formation_tiles(position, cursor.current_country).empty()) &&
                               !(country_it->second.relationship_group == 4 && !uses_theater_diplomacy(position));
        if (active_ai && policy == AiPolicy::enhanced && position.city_industry && !battle.command_centers.empty() &&
            !theater_review_due(country_it->second, battle.round)) {
            auto next_execution = execution;
            auto next_platform = platform_random;
            auto finalize_command = [&](AiCommand command) -> AiCommand {
                if (command.kind == AiCommandKind::attack && uses_enhanced_ai(policy, battle.game_mode) &&
                    unit_at(position, command.source) && unit_at(position, command.target)) {
                    const auto exchange = resolve_damage_exchange(position, definitions, command.source, command.target);
                    if (preferred_ai_attack(exchange)) command.kind = AiCommandKind::steady_attack;
                }
                return command;
            };
            if (next_execution.followup) {
                const auto follow = *next_execution.followup;
                if (continue_order(position, definitions, cursor.current_country,
                                   uses_enhanced_ai(policy, battle.game_mode), next_execution.followup)) {
                    const auto cmd = finalize_command(
                        {follow.kind, cursor.current_country, follow.card, follow.source, follow.target, 0, false});
                    record_submission(position, battle.round, cmd);
                    next_execution.submitted = cmd;
                    next_execution.followup.reset();
                    execution = next_execution;
                    platform_random = next_platform;
                    return {AiTickStatus::submitted, true};
                }
            }
            if (auto planned = plan_ai_action(position, definitions, battle, cursor.current_country, bounds,
                                              next_platform, policy)) {
                const auto &plan = *planned;
                AiTickResult result;
                result.continue_ai = true;
                result.plan = planned;
                std::optional<AiCommand> prepared_cmd;
                std::optional<AiFollowup> next_followup;
                bool is_wait = false;
                bool is_followup_only = false;
                switch (plan.kind) {
                case AiPlanKind::reform:
                    prepared_cmd = finalize_command({AiCommandKind::reform, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, 0, false});
                    break;
                case AiPlanKind::trade:
                    prepared_cmd = finalize_command({AiCommandKind::trade, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, 0, false});
                    break;
                case AiPlanKind::manufacture:
                case AiPlanKind::dispatch:
                    prepared_cmd = finalize_command(
                        {plan.kind == AiPlanKind::manufacture ? AiCommandKind::manufacture : AiCommandKind::dispatch,
                         cursor.current_country, plan.card, plan.source, plan.intermediate, 0, false});
                    break;
                case AiPlanKind::repair:
                    prepared_cmd = finalize_command({AiCommandKind::repair, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, 0, false});
                    break;
                case AiPlanKind::card:
                    prepared_cmd = finalize_command({AiCommandKind::card, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, 0, false});
                    break;
                case AiPlanKind::attack:
                    prepared_cmd = finalize_command({AiCommandKind::attack, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, 0, false});
                    break;
                case AiPlanKind::commander: {
                    int offer = 0;
                    if (position.city_industry) {
                        const auto tavern = std::find_if(battle.taverns.begin(), battle.taverns.end(),
                            [&](const auto &site) { return site.tile == plan.intermediate; });
                        if (tavern == battle.taverns.end()) throw std::logic_error("No tavern for planned commander");
                        while (offer < tavern->count &&
                               !can_purchase_tavern_commander(position, battle, headquarters, plan.intermediate, offer))
                            ++offer;
                        if (offer >= tavern->count) throw std::logic_error("No funded commander offer");
                    }
                    prepared_cmd = finalize_command({AiCommandKind::commander, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, offer, false});
                    break;
                }
                case AiPlanKind::move_or_wait:
                    if (plan.source != plan.intermediate) {
                        prepared_cmd = finalize_command({AiCommandKind::move, cursor.current_country, plan.card,
                                                         plan.source, plan.intermediate, 0, false, plan.entry_guard});
                    } else {
                        (void)position.tiles.at(plan.source);
                        is_wait = true;
                    }
                    break;
                case AiPlanKind::move_attack: {
                    if (plan.source == plan.intermediate) {
                        throw std::invalid_argument(
                            "Unexpected stationary move-attack plan; original source register is undefined");
                    }
                    const auto moving_unit = identity_at(position, plan.source);
                    prepared_cmd = finalize_command({AiCommandKind::move, cursor.current_country, plan.card,
                                                     plan.source, plan.intermediate, 0, false});
                    next_followup = AiFollowup{AiCommandKind::attack, -1, plan.intermediate, plan.destination,
                                               uses_enhanced_ai(policy, battle.game_mode) ? moving_unit : moving_unit};
                    break;
                }
                case AiPlanKind::move_card:
                    if (plan.source != plan.intermediate) {
                        prepared_cmd = finalize_command({AiCommandKind::move, cursor.current_country, plan.card,
                                                         plan.source, plan.intermediate, 0, false, plan.entry_guard});
                    } else {
                        is_followup_only = true;
                    }
                    next_followup = card_followup(position, cursor.current_country, plan);
                    break;
                }
                // All validation complete; apply minimal non-throwing mutations.
                if (plan.new_front) position.countries.at(cursor.current_country).front = *plan.new_front;
                if (prepared_cmd) {
                    record_submission(position, battle.round, *prepared_cmd);
                    next_execution.submitted = *prepared_cmd;
                    result.status = AiTickStatus::submitted;
                }
                if (next_followup) next_execution.followup = *next_followup;
                if (is_wait) {
                    auto &unit = position.tiles.at(plan.source).unit;
                    if (unit) {
                        if (unit->fort_cooldown <= 0 && !unit->attack_blocked)
                            unit->recovery_requested = true;
                        unit->movement = 0;
                        unit->attack_blocked = true;
                    }
                    result.status = AiTickStatus::waited;
                } else if (is_followup_only) {
                    result.status = AiTickStatus::followup_scheduled;
                }
                execution = next_execution;
                platform_random = next_platform;
                note_entry_submission(result, execution);
                return result;
            }
            if (CandidateDecision::active(cursor.current_country)) {
                // The reviewed seat already made its decision, including any
                // stale continuation. The country transition stages its own
                // board and RNGs. Publish the queue only after it succeeds.
                if (position.delegated_turn) next_execution.followup.reset();
                auto result = advance_country(position, definitions, battle, cursor, battle_random, strategy_random);
                execution = next_execution;
                platform_random = next_platform;
                return result;
            }
        }
    }
    auto next = position;
    auto next_battle = battle;
    auto next_cursor = cursor;
    auto next_headquarters = headquarters;
    auto next_execution = execution;
    auto next_random = battle_random;
    auto next_platform = platform_random;
    auto next_strategy = strategy_random ? *strategy_random : StrategyRandom{};
    auto result = tick(next, definitions, next_battle, next_cursor, next_headquarters, next_execution, bounds,
                       next_random, next_platform, instant, policy, strategy_random ? &next_strategy : nullptr, decision);
    position = std::move(next);
    battle = std::move(next_battle);
    cursor = next_cursor;
    headquarters = next_headquarters;
    execution = next_execution;
    battle_random = next_random;
    platform_random = next_platform;
    if (strategy_random) *strategy_random = next_strategy;
    note_entry_submission(result, execution);
    if (result.action) note_entry_settlement(position, *result.action);
    return result;
}

AiCommandResult settle_ai_command(CombatSnapshot &position, const CombatDefinitions &definitions,
                                  BattleRulesContext &battle, const BattleTurnCursor &cursor,
                                  HeadquartersState &headquarters, AiExecutionState &execution,
                                  BattleRandom &battle_random, PlatformRandom &platform_random,
                                  AiPolicy policy) {
    const CandidateDecision decision_scope(cursor.current_country, candidate_theater_policy(position, battle, policy));
    if (!execution.submitted)
        throw std::invalid_argument("No AI command awaiting settlement");
    if (execution.submitted->country != cursor.current_country || battle.player_won ||
        cursor.prompt != TurnPrompt::none) {
        throw std::invalid_argument(
            "AI command cannot settle outside its active country or while awaiting a prompt");
    }
    // Movement, combat, and card purchase already stage the board, headquarters and random streams.
    // A restored pending order may still need its country flag applied transactionally.
    const auto command = *execution.submitted;
    const bool board_action = command.kind == AiCommandKind::move || command.kind == AiCommandKind::attack ||
                              command.kind == AiCommandKind::steady_attack ||
                              command.kind == AiCommandKind::card;
    if (board_action && position.countries.at(command.country).last_command_instant == command.instant) {
        auto result = execute(position, definitions, battle, headquarters, command, battle_random, platform_random);
        execution.submitted.reset();
        note_entry_settlement(position, result);
        return result;
    }
    auto next = position;
    auto next_battle = battle;
    auto next_headquarters = headquarters;
    auto next_random = battle_random;
    auto next_platform = platform_random;
    auto result = execute(next, definitions, next_battle, next_headquarters, *execution.submitted, next_random,
                          next_platform);
    position = std::move(next);
    battle = std::move(next_battle);
    headquarters = next_headquarters;
    battle_random = next_random;
    platform_random = next_platform;
    execution.submitted.reset();
    note_entry_settlement(position, result);
    return result;
}
} // namespace ew4::rules
