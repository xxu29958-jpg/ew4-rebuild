#include "rules/unit_turn.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/city_simulation.hpp"
#include "rules/fire.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/morale.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>

namespace ew4::rules {
namespace {

std::int32_t add_word(std::int32_t left, std::int32_t right) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
}

std::int32_t recovery_items(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions, int function) {
    std::int32_t result = 0;
    if (!unit.commander) return result;
    for (const auto id : unit.commander->items) {
        if (id < 0) continue;
        const auto& item = definitions.items.at(id);
        // These consumers sum both slots without filtering target category.
        if (item.function == function) result = add_word(result,item.value);
    }
    return result;
}

std::int32_t adjacent_recovery(const CombatSnapshot& position, const CombatDefinitions& definitions, int id) {
    const auto& source = position.tiles.at(static_cast<std::size_t>(id));
    if (!source.country || !source.unit) return 0;
    const int src_country = *source.force_country();
    std::int32_t total = 0;
    for (const auto neighbor : position.grid.neighbors(id)) {
        if (neighbor < 0) continue;
        const auto& tile = position.tiles.at(static_cast<std::size_t>(neighbor));
        if (!tile.active || !tile.country || !tile.unit || !tile.unit->commander) continue;
        if (countries_allied(position, src_country, *tile.force_country())) {
            total = add_word(total,recovery_items(*tile.unit,definitions,13));
        }
    }
    return total;
}

} // namespace

std::int32_t construction_supply(const CombatTileSnapshot& tile, const CombatDefinitions& definitions) {
    if (!tile.construction || tile.construction->level <= 0) return 0;
    const auto& levels = definitions.construction_supply.at(tile.construction->type);
    const auto index = static_cast<std::size_t>(tile.construction->level - 1);
    const std::int32_t raw = index < levels.size() ? levels[index] : 0;
    return (raw * durability_supply_permille(*tile.construction)) / 1000;
}

std::int32_t station_supply(const CombatSnapshot& position, const CombatTileSnapshot& tile,
                            const CombatDefinitions& definitions) {
    if (tile.industry_disrupted) return 0;
    if (tile.guest_country && (!tile.country || !countries_can_pass(position, *tile.guest_country, *tile.country)))
        return 0;
    return construction_supply(tile, definitions);
}

std::int32_t commander_strength_bonus(const CombatUnitSnapshot& unit) {
    if (!unit.commander) return 0;
    constexpr std::array<int,15> rank_strength{5,10,25,20,28,36,44,54,64,74,86,98,110,125,150};
    const auto rank = unit.commander->rank;
    if (rank < 0 || rank >= static_cast<int>(rank_strength.size())) {
        throw std::invalid_argument("Commander rank outside HP table");
    }
    return rank_strength[static_cast<std::size_t>(rank)];
}

std::int32_t commander_nobility_recovery(std::int32_t rank) {
    constexpr std::array<int,10> recovery{0,1,2,3,4,5,6,7,8,10};
    if (rank < 0 || rank >= static_cast<int>(recovery.size()))
        throw std::invalid_argument("Commander nobility outside recovery table");
    return recovery[static_cast<std::size_t>(rank)];
}

std::int32_t commander_movement_bonus(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions) {
    if (!unit.commander) return 0;
    const auto category = definitions.armies.at(unit.definition_index).category;
    const auto& general = *unit.commander;
    std::int32_t bonus = general.abilities[6];
    if (category == ArmyCategory::navy) {
        bonus = commander_has_skill(definitions,unit,18) ? 1 : 0;
    } else if (category == ArmyCategory::artillery && commander_has_skill(definitions,unit,6)) {
        bonus = add_word(bonus,2);
    }
    for (const auto id : general.items) {
        if (id < 0) continue;
        const auto& item = definitions.items.at(id);
        if (item.function == 9 && (item.target_category == -1 || item.target_category == static_cast<int>(category))) {
            bonus = add_word(bonus,item.value);
        }
    }
    return bonus;
}

void restore_unit_strength(CombatUnitSnapshot& unit, std::int32_t amount) {
    unit.strength = std::min(add_word(unit.strength,amount),unit.maximum_strength);
}

std::int32_t supplied_movement(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions) {
    auto movement = definitions.armies.at(unit.definition_index).movement;
    if (movement > 0 && (unit.equipment == OrdnanceId::gribeauval_carriage ||
                         unit.equipment == OrdnanceId::copper_sheathing)) ++movement;
    if (movement > 0) movement = add_word(movement, commander_movement_bonus(unit, definitions));
    return movement;
}

std::int32_t movement_after_isolation(std::int32_t allowance, std::int32_t turns_isolated) {
    if (turns_isolated >= 2 && allowance > 1)
        return std::max(1, allowance - std::min(turns_isolated - 1, 3));
    return allowance;
}

std::int32_t refreshed_movement(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions) {
    return movement_after_isolation(supplied_movement(unit, definitions), unit.turns_isolated);
}

UnitTurnRefresh begin_unit_turn(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                               const CombatCountrySnapshot& country, std::int32_t round) {
    auto next = unit;
    const auto& army = definitions.armies.at(unit.definition_index);
    next.movement = refreshed_movement(unit, definitions);
    const auto maximum = add_word(army.base_strength,commander_strength_bonus(unit));
    if (maximum <= 0 || unit.maximum_strength <= 0) {
        throw std::invalid_argument("Unit turn requires a positive strength definition and previous maximum");
    }
    if (maximum != unit.maximum_strength) {
        const auto product = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(unit.strength)
                                                       * static_cast<std::uint32_t>(maximum));
        next.strength = product / unit.maximum_strength;
        next.maximum_strength = maximum;
    }
    next.strength = std::min(next.strength,maximum);
    next.attack_blocked = false;
    UnitTurnRefresh result{};
    if (next.fort_cooldown > 0) {
        --next.fort_cooldown;
        result.cooldown_expired = next.fort_cooldown == 0;
    }
    if (next.morale_duration > 0) {
        --next.morale_duration;
        if (next.morale_duration == 0) next.base_morale = 0;
    }
    if (next.behavior_round > 0 && next.behavior_round == round) {
        next.behavior = next.pending_behavior;
        next.behavior_round = 0;
        result.scheduled_behavior_applied = true;
    }
    recalculate_morale(next,definitions,country);
    unit = next;
    return result;
}

void finish_tile_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                      std::int32_t id, BattleRandom& random, std::optional<int> turn_country) {
    position.grid.require_tile(id);
    auto next = position.tiles.at(static_cast<std::size_t>(id));
    auto next_random = random;
    const auto supply = station_supply(position, next, definitions);
    if (next.unit && (!turn_country || next.force_country() == turn_country)) {
        if (!next.country) throw std::invalid_argument("Unit turn tile lacks country");
        auto& unit = *next.unit;
        const auto& country = position.countries.at(*next.force_country());
        if (country.morale_pressure == 0 && unit.turns_isolated < 2) {
            const bool resting = resting_for_recovery(unit.fort_cooldown, unit.attack_blocked, unit.recovery_requested);
            if (resting) {
                restore_unit_strength(unit,supply);
                unit.recovery_requested = false;
                constexpr std::array<int,6> veteran_recovery{0,2,3,4,5,6};
                if (unit.veteran_level < 0) throw std::invalid_argument("Negative veteran recovery index");
                restore_unit_strength(unit,veteran_recovery[static_cast<std::size_t>(std::min(unit.veteran_level,5))]);
                if (!next.construction) restore_unit_strength(unit,recovery_items(unit,definitions,5));
            }
            const auto adjacent = adjacent_recovery(position,definitions,id);
            if (adjacent > 0) restore_unit_strength(unit,adjacent);
            if (unit.commander) {
                restore_unit_strength(unit,commander_nobility_recovery(unit.commander->nobility_rank));
            }
        }
        finish_unit_fire_and_actions(unit,next_random);
        std::int32_t situation = 0;
        if (is_surrounded(position,id)) situation = 2;
        else if (has_opposed_enemies(position,id) && !is_connected_trench_line(position, id)) situation = 1;
        set_morale_situation(unit,definitions,country,situation);
    }
    if (!turn_country || next.country == turn_country) (void)advance_tile_fire(next,next_random);
    position.tiles.at(static_cast<std::size_t>(id)) = next;
    random = next_random;
}

} // namespace ew4::rules
