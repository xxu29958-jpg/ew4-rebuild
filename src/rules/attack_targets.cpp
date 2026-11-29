#include "rules/attack_targets.hpp"
#include "rules/ai_allegiance.hpp"

#include <algorithm>
#include <stdexcept>

namespace ew4::rules {
namespace {
const CombatTileSnapshot& checked_tile(const CombatSnapshot& position, std::int32_t id) {
    position.grid.require_tile(id);
    if (position.tiles.size() != static_cast<std::size_t>(position.grid.tile_count())) {
        throw std::invalid_argument("Attack query requires a complete world tile array");
    }
    return position.tiles.at(static_cast<std::size_t>(id));
}

bool attack_ready(const CombatUnitSnapshot& unit) {
    return unit.fort_cooldown <= 0 && !unit.attack_blocked && unit.morale != -3;
}

std::int32_t relationship_group(const CombatSnapshot& position, const CombatTileSnapshot& tile) {
    if (!tile.force_country()) throw std::invalid_argument("Occupied attack-query tile has no country");
    return position.countries.at(*tile.force_country()).relationship_group;
}
} // namespace

bool has_available_action(const CombatSnapshot& position, std::int32_t source) {
    const auto& tile = checked_tile(position, source);
    if (!tile.unit) return false;
    const auto& unit = *tile.unit;
    if (unit.movement > 0 && unit.morale != -3) return true;
    return unit.fort_cooldown <= 0 && !unit.attack_blocked;
}

bool attack_range_allows(const CombatSnapshot& position, const CombatDefinitions& definitions,
                         std::int32_t source, std::int32_t origin, std::int32_t target) {
    const auto& source_tile = checked_tile(position, source);
    const auto& target_tile = checked_tile(position, target);
    position.grid.require_tile(origin);
    if (!source_tile.unit || !target_tile.unit || !attack_ready(*source_tile.unit)) return false;
    const auto& definition = definitions.armies.at(source_tile.unit->definition_index);
    const auto distance = position.grid.distance(origin, target);
    return distance >= definition.minimum_range && distance <= definition.maximum_range;
}

std::vector<std::int32_t> attack_targets(const CombatSnapshot& position,
                                         const CombatDefinitions& definitions, std::int32_t source,
                                         std::span<const std::uint8_t> visible) {
    if (!visible.empty() && visible.size() != position.tiles.size()) throw std::invalid_argument("Invalid visibility extent");
    const auto& source_tile = checked_tile(position, source);
    if (!source_tile.unit || !attack_ready(*source_tile.unit)) return {};
    const auto& definition = definitions.armies.at(source_tile.unit->definition_index);
    const auto group = relationship_group(position, source_tile);
    const int source_country = *source_tile.force_country();
    const auto width = position.grid.width;
    const auto height = position.grid.height;
    const std::int64_t radius = definition.maximum_range;
    const std::int64_t source_x = source % width;
    const std::int64_t source_y = source / width;
    const auto left = std::max<std::int64_t>(0, source_x - radius);
    const auto right = std::min<std::int64_t>(width - 1, source_x + radius);
    const auto top = std::max<std::int64_t>(0, source_y - radius);
    const auto bottom = std::min<std::int64_t>(height - 1, source_y + radius);
    std::vector<std::int32_t> result;
    for (auto y = top; y <= bottom; ++y) {
        for (auto x = left; x <= right; ++x) {
            const auto target = static_cast<std::int32_t>(y * width + x);
            if (!visible.empty() && !visible[target]) continue;
            const auto distance = position.grid.distance(source, target);
            if (distance < definition.minimum_range || distance > definition.maximum_range) continue;
            const auto& tile = position.tiles.at(static_cast<std::size_t>(target));
            if (!tile.unit) continue;
            const bool target_is_enemy = uses_theater_diplomacy(position)
                                           ? (tile.force_country() && countries_hostile(position, source_country, *tile.force_country()))
                                           : (relationship_group(position, tile) != group);
            if (target_is_enemy) result.push_back(target);
        }
    }
    return result;
}

std::vector<std::int32_t> attack_targets(const CombatSnapshot& position,
                                         const CombatDefinitions& definitions, std::int32_t source) {
    return attack_targets(position, definitions, source, {});
}

void refresh_country_attack_cache(CombatSnapshot& position, const CombatDefinitions& definitions, int country_id) {
    for (int id : formation_tiles(position, country_id)) {
        auto& unit = position.tiles.at(static_cast<std::size_t>(id)).unit;
        if (unit && has_available_action(position,id)) {
            unit->attack_available_cached = !attack_targets(position,definitions,id).empty();
        }
    }
}
} // namespace ew4::rules
