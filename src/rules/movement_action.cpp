#include "rules/movement_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/morale.hpp"
#include "rules/trigger_effect.hpp"
#include "rules/commander_progression.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace ew4::rules {
namespace {
bool sea(const CombatTileSnapshot& tile) { return tile.terrain_id == 1; }

bool expansion_allowed(const CombatTileSnapshot& tile) {
    return tile.active && !sea(tile) && !tile.unit && tile.objective == 0
           && (!tile.construction || tile.construction->type == 4);
}

void change_owner(CombatSnapshot& position, int id, std::optional<int> owner,
                  std::vector<TerritoryChange>& changes) {
    const auto change = change_territory_owner(position,id,owner);
    if (change) changes.push_back(*change);
}

bool capture_event(CombatSnapshot& position, const CombatDefinitions& definitions, int destination,
                   int former_owner, int active_country, BattleRulesContext& battle,
                   BattleRandom& random, MovementResult& result) {
    auto& tile = position.tiles.at(static_cast<std::size_t>(destination));
    if (tile.capture_event < 0 || position.countries.at(former_owner).relationship_group
                                 == position.countries.at(active_country).relationship_group) return false;
    const auto found = std::find_if(battle.events.begin(),battle.events.end(),
        [&](const auto& event) { return event.id == tile.capture_event; });
    bool executed = false;
    if (found != battle.events.end() && !found->consumed) {
        // The display consumer resolves this ID through its dialogue catalog.
        // Effects occur immediately, before the original dialogue is dismissed.
        if (found->dialogue_id >= 0) result.dialogue_requests.push_back(found->dialogue_id);
        const int affected_country = found->effect == 0 ? active_country : former_owner;
        const auto changes = apply_trigger_effect(position,definitions,*found,affected_country,random);
        result.morale_changes.insert(result.morale_changes.end(),changes.begin(),changes.end());
        found->consumed = true;
        result.consumed_events.push_back(found->id);
        executed = true;
    }
    tile.capture_event = -1;
    return executed;
}

void capture_followup(CombatSnapshot& position, int destination, int former_owner, int active_country,
                      bool event_executed, bool instant, BattleRandom& random, MovementResult& result) {
    auto& former = position.countries.at(former_owner);
    const auto& active = position.countries.at(active_country);
    const auto& tile = position.tiles.at(static_cast<std::size_t>(destination));
    if (tile.construction && tile.construction->type != 4 && !active.ai_controlled && former.ai_controlled) {
        const bool allied = former.relationship_group == active.relationship_group;
        if (allied || former.relationship_group == 4) {
            int notice = allied ? 0 : 2;
            if (!former.capture_warning_issued) {
                if (!event_executed) former.capture_warning_issued = true;
            } else if (allied) {
                if (random.draw(100) <= 29) {
                    former.relationship_group = 4;
                    former.capture_warning_issued = false;
                    notice = 1;
                }
            } else if (random.draw(100) <= 49) {
                const int shift = random.draw(100) <= 49 ? 1 : 2;
                int group = active.relationship_group + shift;
                if (group >= 4) group -= 3;
                former.relationship_group = group;
                notice = 3;
            }
            if (!event_executed) result.diplomacy_notice = notice;
            return;
        }
    }
    if (event_executed || instant || !tile.unit->commander || !tile.construction) return;
    const auto& building = *tile.construction;
    const bool major = (building.type == 0 && building.level > 3)
                       || (building.type == 1 && building.level > 2)
                       || (building.type == 2 && building.level > 1);
    if (major && random.draw(100) <= 19) result.commander_quote = tile.unit->commander->definition_id;
}
}

MovementResult execute_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                                int active_country, int source, int destination,
                                BattleRulesContext& battle, BattleRandom& random, bool instant, HeadquartersState* headquarters) {
    validate_territory_order(position);
    position.grid.require_tile(source);
    position.grid.require_tile(destination);
    if (!position.countries.contains(active_country)) throw std::invalid_argument("Unknown active country");
    const auto& origin = position.tiles.at(static_cast<std::size_t>(source));
    const auto& target = position.tiles.at(static_cast<std::size_t>(destination));
    if (!origin.active || !target.active) return {MovementStatus::inactive_tile};
    if (!origin.unit) return {MovementStatus::no_unit};
    if (origin.country != active_country) return {MovementStatus::wrong_country};
    if (origin.unit->movement <= 0) return {MovementStatus::exhausted};
    if (origin.unit->morale == -3) return {MovementStatus::panic};
    if (target.unit) return {MovementStatus::occupied};
    const auto search = query_movement(position, definitions, source, {active_country, true, -1});
    const auto path = search.path_to(destination);
    if (path.empty()) return {MovementStatus::unreachable};

    // Stage the entire transition: unresolved arrival effects or invalid
    // downstream definitions must never leave a moved unit/half-owned route.
    CombatSnapshot next = position;
    next.countries.at(active_country).last_command_instant = instant;
    auto next_headquarters = headquarters ? *headquarters : HeadquartersState{};
    auto next_battle = battle;
    auto next_random = random;
    MovementResult result{MovementStatus::applied, path};
    auto moving = std::move(*next.tiles.at(static_cast<std::size_t>(source)).unit);
    auto& departure = next.tiles.at(static_cast<std::size_t>(source));
    departure.unit.reset();
    if (sea(departure) && !departure.construction) {
        change_owner(next, source, {}, result.territory_changes);
    }
    result.morale_changes = update_neighbor_morale(next, definitions, source);
    for (std::size_t step = 1; step + 1 < path.size(); ++step) {
        const int intermediate = path[step];
        if (sea(next.tiles.at(static_cast<std::size_t>(intermediate)))) continue;
        // Original visits the intermediate tile first, then directions 0..5.
        // Destination can therefore become owned before the arrival consumer.
        std::vector<int> candidates{intermediate};
        for (const int id : next.grid.neighbors(intermediate)) if (id >= 0) candidates.push_back(id);
        for (const int id : candidates) {
            const auto& tile = next.tiles.at(static_cast<std::size_t>(id));
            if (!expansion_allowed(tile) || tile.country == active_country) continue;
            if (moving.commander && moving.commander->headquarters_owned && tile.construction && battle.game_mode != 3) {
                if (!headquarters || !owns_commander(next_headquarters,moving.commander->definition_id))
                    return {MovementStatus::commander_capture_required, path, {}, {}, id};
                credit_commander_capture(moving,definitions,*tile.construction,battle.game_mode);
            }
            change_owner(next, id, active_country, result.territory_changes);
        }
    }
    auto& arrival = next.tiles.at(static_cast<std::size_t>(destination));
    const auto former_owner = arrival.country;
    const bool captured = former_owner != active_country;
    if (captured && moving.commander && moving.commander->headquarters_owned
        && arrival.construction && battle.game_mode != 3) {
        if (!headquarters || !owns_commander(next_headquarters,moving.commander->definition_id))
            return {MovementStatus::commander_capture_required, path, {}, {}, destination};
        credit_commander_capture(moving,definitions,*arrival.construction,battle.game_mode);
    }
    moving.movement = 0;
    arrival.unit = std::move(moving);
    if (captured) {
        change_owner(next,destination,active_country,result.territory_changes);
        bool defeated = false;
        if (former_owner && country_is_defeated(next,*former_owner)) {
            for(int id:next.countries.at(*former_owner).territory_order) {
                auto& unit=next.tiles.at(id).unit;
                if(unit && !return_headquarters_commander(*unit,headquarters ? &next_headquarters : nullptr))
                    return {MovementStatus::commander_capture_required,path,{}, {},id};
            }
            const auto transfer = transfer_defeated_country(next,*former_owner,active_country);
            result.removed_units = transfer.removed_units;
            result.territory_changes.insert(result.territory_changes.end(),transfer.territory_changes.begin(),
                                             transfer.territory_changes.end());
            defeated = true;
        }
        result.battle_ended = refresh_battle_result(next,next_battle);
        if (!result.battle_ended && former_owner) {
            const bool event_executed = capture_event(next,definitions,destination,*former_owner,
                                                       active_country,next_battle,next_random,result);
            if (next_battle.game_mode != 3 && !defeated) {
                capture_followup(next,destination,*former_owner,active_country,event_executed,instant,next_random,result);
            }
        }
    }
    // Original arrival 4f74a publishes this unit's attack indicator before the
    // final neighborhood morale update. Do not refresh other countries here.
    // Defeated-country transfer replaces the position storage, so reacquire
    // the arrived unit instead of retaining the pre-transfer tile reference.
    auto& settled_unit = *next.tiles.at(static_cast<std::size_t>(destination)).unit;
    settled_unit.attack_available_cached = !attack_targets(next, definitions, destination).empty();
    const auto arrival_morale = update_neighbor_morale(next, definitions, destination);
    result.morale_changes.insert(result.morale_changes.end(), arrival_morale.begin(), arrival_morale.end());
    validate_territory_order(next);
    position = std::move(next);
    battle = std::move(next_battle);
    random = next_random;
    if(headquarters) *headquarters=std::move(next_headquarters);
    return result;
}
} // namespace ew4::rules
