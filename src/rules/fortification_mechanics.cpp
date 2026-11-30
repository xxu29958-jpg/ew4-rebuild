#include "rules/fortification_mechanics.hpp"
#include "rules/ai_allegiance.hpp"

#include <algorithm>
#include <array>

namespace ew4::rules {

bool is_trench_or_bunker(std::optional<int> installation) {
    return installation && (*installation == 0 || *installation == 2);
}

std::uint8_t compute_trench_bitmask(const CombatSnapshot& position, int tile_id) {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= position.tiles.size()) return 0;
    const auto& tile = position.tiles.at(static_cast<std::size_t>(tile_id));
    if (!tile.active || tile.terrain_id == 1 || !is_trench_or_bunker(tile.installation) || !tile.country) return 0;
    if (position.dynamic_battlefield && tile.installation_durability < 30) return 0;

    std::uint8_t mask = 0;
    const auto neighbors = position.grid.neighbors(tile_id);
    for (int d = 0; d < 6; ++d) {
        const int nid = neighbors[static_cast<std::size_t>(d)];
        if (nid < 0) continue;
        const auto& other = position.tiles.at(static_cast<std::size_t>(nid));
        if (!other.active || other.terrain_id == 1 || !is_trench_or_bunker(other.installation) || !other.country)
            continue;
        if (position.dynamic_battlefield && other.installation_durability < 30) continue;
        if (*other.country == *tile.country || countries_allied(position, *tile.country, *other.country)) {
            mask |= static_cast<std::uint8_t>(1u << d);
        }
    }
    return mask;
}

bool is_connected_trench_line(const CombatSnapshot& position, int tile_id) {
    if (!position.dynamic_battlefield) return false;
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= position.tiles.size()) return false;
    const auto& tile = position.tiles.at(static_cast<std::size_t>(tile_id));
    if (!is_trench_or_bunker(tile.installation) || tile.installation_durability < 30 || !tile.country) return false;
    const std::uint8_t mask = compute_trench_bitmask(position, tile_id);
    int connected = 0;
    for (int d = 0; d < 6; ++d) {
        if ((mask & (1u << d)) != 0) ++connected;
    }
    return connected >= 2;
}

float fortification_defense_reduction(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                      int target_tile, ArmyCategory attacker_category) {
    const auto& tile = position.tiles.at(static_cast<std::size_t>(target_tile));
    if (!tile.installation) return 0.0f;
    const int inst = *tile.installation;
    const auto group = static_cast<std::size_t>(std::min(static_cast<int>(attacker_category), 2));
    float base = 0.0f;
    if (const auto found = definitions.installation_penalties.find(inst);
        found != definitions.installation_penalties.end()) {
        base = static_cast<float>(found->second[group]) / 100.0f;
    }
    if (!position.dynamic_battlefield) return base;

    const int dur = tile.installation_durability;
    if (dur < 30) return 0.0f; // Ruined earthworks lose military protection.

    float reduction = 0.0f;
    if (is_trench_or_bunker(tile.installation)) {
        const bool ranged = attacker_category == ArmyCategory::artillery || attacker_category == ArmyCategory::navy;
        const float intact_bonus = ranged ? 0.25f : 0.12f;
        const float full = std::max(base, intact_bonus);
        reduction = dur >= 70 ? full : (full * 0.5f);
        if (is_connected_trench_line(position, target_tile)) {
            reduction += 0.05f;
        }
    } else {
        reduction = dur >= 70 ? base : (base * 0.55f);
    }
    return reduction;
}

float fortification_assault_multiplier(const CombatSnapshot& position, int from_tile, int to_tile,
                                       ArmyCategory attacker_category,
                                       const TileRelocation* reloc) {
    if (!position.dynamic_battlefield) return 1.0f;
    if (attacker_category != ArmyCategory::infantry && attacker_category != ArmyCategory::cavalry) return 1.0f;
    const auto& target = position.tiles.at(static_cast<std::size_t>(to_tile));
    if (!is_trench_or_bunker(target.installation) || target.installation_durability < 30) return 1.0f;
    if (from_tile >= 0 && static_cast<std::size_t>(from_tile) < position.tiles.size()) {
        const auto& src = position.tiles.at(static_cast<std::size_t>(from_tile));
        const auto src_fc = relocated_force_country_at(position, from_tile, reloc);
        const auto dst_fc = relocated_force_country_at(position, to_tile, reloc);
        if (is_trench_or_bunker(src.installation) && src_fc && dst_fc &&
            (*src_fc == *dst_fc || countries_allied(position, *src_fc, *dst_fc))) {
            return 1.0f;
        }
    }
    return target.installation_durability >= 70 ? 0.90f : 0.95f;
}

int fortification_movement_penalty(const CombatSnapshot& position, int destination_tile, int moving_country,
                                   ArmyCategory category) {
    if (!position.dynamic_battlefield || category == ArmyCategory::navy) return 0;
    const auto& tile = position.tiles.at(static_cast<std::size_t>(destination_tile));
    if (!tile.installation || tile.installation_durability < 30) return 0;
    if (!tile.country || !countries_hostile(position, moving_country, *tile.country)) return 0;
    if (tile.installation_durability >= 70) {
        return is_trench_or_bunker(tile.installation) ? 3 : 2;
    }
    return 1;
}

void apply_fortification_combat_wear(CombatTileSnapshot& tile, const CombatUnitSnapshot* attacker,
                                     const CombatDefinitions& definitions, int dealt_damage) {
    if (!tile.installation) return;
    int wear = 12;
    bool leave_crater = false;
    if (attacker) {
        const auto& army = definitions.armies.at(attacker->definition_index);
        const bool is_sapper = army.type == 5 || commander_has_skill(definitions, *attacker, 4);
        if (is_sapper) {
            wear = 40;
            leave_crater = true;
        } else if (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy) {
            wear = std::clamp(28 + dealt_damage / 5, 30, 45);
            leave_crater = true;
        }
    }
    tile.installation_durability = std::max(0, tile.installation_durability - wear);
    if (leave_crater) tile.battlefield_scars |= std::uint8_t{0x01u};
    if (tile.installation_durability == 0) {
        tile.installation.reset();
        tile.installation_durability = 100;
        tile.battlefield_scars |= std::uint8_t{0x03u};
    }
}

} // namespace ew4::rules
