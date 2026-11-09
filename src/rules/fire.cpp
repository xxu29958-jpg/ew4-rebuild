#include "rules/fire.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace ew4::rules {
namespace {

std::int32_t wrapped_product(std::int32_t value, std::uint32_t factor) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(value) * factor);
}

std::int32_t decayed_fire(std::int32_t intensity, std::int32_t roll) {
    if (intensity > 2) {
        if (roll <= 49) return 2;
        if (roll <= 79) return 1;
    } else if (intensity == 2 && roll <= 54) {
        return 1;
    }
    return 0;
}

} // namespace

bool apply_weapon_fire(CombatTileSnapshot& target, const CombatDefinitions& definitions,
                       std::int32_t weapon, BattleRandom& random) {
    if (weapon != 3 && weapon != 4) return false;
    const bool sea = target.terrain_id == 1;
    if ((!sea && target.fire > 0) || (sea && target.unit && target.unit->fire > 0)) return false;
    if (target.unit && (commander_has_skill(definitions,*target.unit,2)
                       || commander_has_item_function(definitions,*target.unit,16))) return false;
    std::array<int,3> chances{6,3,1};
    if (target.construction) chances = {6,4,2};
    else if (target.vegetation == 1) chances = {6,5,4};
    else if (target.vegetation > 1) chances = {6,6,6};
    if (weapon == 4) {
        for (auto& chance : chances) chance = chance * 5 / 2;
    }
    auto next_random = random;
    const auto roll = next_random.draw(100);
    int total = 0;
    int intensity = 0;
    for (std::size_t index = 0; index < chances.size(); ++index) {
        total += chances[index];
        if (roll < total) { intensity = static_cast<int>(index) + 1; break; }
    }
    bool write_unit = false;
    if (intensity != 0 && sea && target.unit) {
        const auto& army = definitions.armies.at(target.unit->definition_index);
        write_unit = army.category == ArmyCategory::navy || target.unit->transported;
    }
    // Definition failures leave both the target and RNG unchanged.
    random = next_random;
    if (intensity == 0) return false;
    if (!sea) target.fire = intensity;
    else if (write_unit) target.unit->fire = intensity;
    return true;
}

void apply_fire_damage(CombatUnitSnapshot& unit, std::int32_t intensity) {
    if (unit.strength == 0) return;
    std::int32_t damage = 0;
    if (intensity > 2) damage = wrapped_product(unit.maximum_strength,8) / 100;
    else if (intensity == 2) damage = wrapped_product(unit.maximum_strength,6) / 100;
    else if (intensity == 1) damage = unit.maximum_strength / 25;
    const auto remaining = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(unit.strength)
                                                     - static_cast<std::uint32_t>(damage));
    unit.strength = std::max(1,remaining);
}

void finish_unit_fire_and_actions(CombatUnitSnapshot& unit, BattleRandom& random) {
    if (unit.fire > 0) {
        apply_fire_damage(unit,unit.fire);
        unit.fire = decayed_fire(unit.fire,random.draw(100));
    }
    unit.movement = 0;
    unit.attack_blocked = true;
}

bool advance_tile_fire(CombatTileSnapshot& tile, BattleRandom& random) {
    bool degraded = false;
    if (tile.construction && tile.construction->type == 4 && tile.construction->level > 1
        && (tile.fire > 0 || (tile.unit && tile.unit->fire > 0))) {
        if (random.draw(100) <= 29) {
            tile.construction->level = 1;
            degraded = true;
        }
    }
    if (tile.fire > 0) {
        if (tile.unit) apply_fire_damage(*tile.unit,tile.fire);
        tile.fire = decayed_fire(tile.fire,random.draw(100));
    }
    return degraded;
}

} // namespace ew4::rules
