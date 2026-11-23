#include "rules/tile_damage.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/trigger_effect.hpp"
#include "rules/unit_progression.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace ew4::rules {
namespace {
bool headquarters_unit(const CombatUnitSnapshot& unit) {
    return unit.commander && unit.commander->headquarters_owned;
}

TileDamageResult settle_damage(CombatSnapshot& position, const CombatDefinitions& definitions,
                              const TileDamageInput& input, BattleRulesContext& battle,
                              BattleRandom& random, PlatformRandom& platform_random, HeadquartersState* headquarters) {
    auto& tile = position.tiles.at(static_cast<std::size_t>(input.tile));
    if (!tile.unit) return {TileDamageStatus::no_unit};
    TileDamageResult result{TileDamageStatus::applied};
    if (!apply_strength_damage(*tile.unit,input.damage)) return result;
    const auto victim = *tile.unit;
    const auto owner = tile.force_country();
    const bool immediate = input.active_country.has_value() && input.instant;
    const bool quotes_enabled = battle.game_mode != 3 && battle.game_mode != 4;
    if (victim.commander) {
        // Scenario commanders always belong to a country in loaded original data.
        if (!owner) throw std::invalid_argument("Dying commander has no country");
        if (victim.death_event >= 0) {
            const auto event = std::find_if(battle.events.begin(),battle.events.end(),
                [&](const auto& candidate) { return candidate.id == victim.death_event; });
            if (event != battle.events.end() && !event->consumed) {
                if (event->dialogue_id >= 0) result.dialogue_requests.push_back(event->dialogue_id);
                const auto end = std::find(event->country_name.begin(),event->country_name.end(),'\0');
                if (end == event->country_name.end()) throw std::invalid_argument("Unterminated event country");
                const std::string name(event->country_name.begin(),end);
                int affected_country = *owner;
                for (const auto& [id,country] : position.countries) {
                    if (country.name == name) {
                        affected_country = id;
                        break;
                    }
                }
                result.morale_changes = apply_trigger_effect(position,definitions,*event,affected_country,random);
                event->consumed = true;
                result.consumed_events.push_back(event->id);
            }
        }
        if (!immediate && quotes_enabled && victim.death_event < 0 && victim.commander->definition_id > 0) {
            result.quotes.push_back({CommanderQuoteKind::death,*owner,victim.commander->definition_id,
                                     platform_random.draw(6) + 1});
        }
    }
    if (!return_headquarters_commander(*tile.unit,headquarters))
        return {TileDamageStatus::headquarters_lifecycle_required};
    if (victim.equipment != OrdnanceId::none)
        ++position.depots[input.tile].stock[static_cast<int>(victim.equipment)];
    const bool abroad = tile.guest_country.has_value();
    tile.unit.reset();
    set_guest_country(position, input.tile, std::nullopt);
    result.died = true;
    result.deferred_visual_removal = !immediate;
    result.removed_units.push_back(input.tile);
    if (owner) {
        if (country_is_defeated(position,*owner)) {
            for (const int id : formation_tiles(position, *owner)) {
                auto& remaining = position.tiles.at(static_cast<std::size_t>(id)).unit;
                if (remaining && headquarters_unit(*remaining) && !return_headquarters_commander(*remaining,headquarters)) {
                    return {TileDamageStatus::headquarters_lifecycle_required};
                }
            }
            const auto transfer = transfer_defeated_country(position,*owner,input.killer_country);
            result.removed_units.insert(result.removed_units.end(),transfer.removed_units.begin(),transfer.removed_units.end());
            result.territory_changes = transfer.territory_changes;
            return result; // Original skips victory refresh and kill quote on this branch.
        }
        if (!abroad && !tile.construction && tile.terrain_id == 1) {
            const auto change = change_territory_owner(position,input.tile,{});
            if (change) result.territory_changes.push_back(*change);
        }
        if (victim.objective != 0) {
            result.battle_ended = refresh_battle_result(position,battle);
            if (result.battle_ended) {
                (void)settle_hegemony_achievement(position, battle);
                return result;
            }
        }
    }
    if (!victim.commander && !immediate && input.killer_commander > 0) {
        const int roll = random.draw(100); // Still consumed without a killer country or in modes 3/4.
        if (roll <= 7 && input.killer_country && quotes_enabled) {
            result.quotes.push_back({CommanderQuoteKind::kill,*input.killer_country,input.killer_commander,
                                     platform_random.draw(6) + 1});
        }
    }
    return result;
}
}

TileDamageResult apply_tile_damage(CombatSnapshot& position, const CombatDefinitions& definitions,
                                  const TileDamageInput& input, BattleRulesContext& battle,
                                  BattleRandom& random, PlatformRandom& platform_random, HeadquartersState* headquarters) {
    validate_territory_order(position);
    position.grid.require_tile(input.tile);
    if (input.damage < 0) throw std::invalid_argument("Negative tile damage");
    for (const auto country : {input.killer_country,input.active_country}) {
        if (country && !position.countries.contains(*country)) throw std::invalid_argument("Unknown damage country");
    }
    auto next = position;
    auto next_battle = battle;
    auto next_random = random;
    auto next_platform = platform_random;
    auto next_headquarters = headquarters ? *headquarters : HeadquartersState{};
    auto result = settle_damage(next,definitions,input,next_battle,next_random,next_platform,headquarters ? &next_headquarters : nullptr);
    if (result.status != TileDamageStatus::applied) return result;
    validate_territory_order(next);
    position = std::move(next);
    battle = std::move(next_battle);
    random = next_random;
    platform_random = next_platform;
    if(headquarters) *headquarters = std::move(next_headquarters);
    return result;
}
}
