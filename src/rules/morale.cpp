#include "rules/morale.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/fortification_mechanics.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace ew4::rules {
namespace {

std::int32_t add_word(std::int32_t left, std::int32_t right) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
}

std::int32_t effective_morale(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                              const CombatCountrySnapshot& country) {
    auto value = unit.base_morale;
    if (unit.morale_duration <= 2) {
        std::int32_t penalty = 0;
        if (unit.morale_situation == 1) penalty = -1;
        else if (unit.morale_situation == 2) penalty = -2;
        if (country.morale_pressure > 1 && !commander_has_skill(definitions, unit, 22)) {
            penalty = add_word(penalty, -country.morale_pressure);
            penalty = std::max(-3, add_word(penalty, 1));
        }
        value = std::max(-3, add_word(value, penalty));
    }
    if (value < 0 && commander_has_skill(definitions, unit, 3)) value = 0;
    return value;
}

const CombatTileSnapshot& checked_tile(const CombatSnapshot& position, std::int32_t id) {
    position.grid.require_tile(id);
    if (position.tiles.size() != static_cast<std::size_t>(position.grid.tile_count())) {
        throw std::invalid_argument("Morale query requires a complete world tile array");
    }
    return position.tiles.at(static_cast<std::size_t>(id));
}

std::int32_t group(const CombatSnapshot& position, const CombatTileSnapshot& tile) {
    if (!tile.force_country()) throw std::invalid_argument("Morale query references an occupied tile without country");
    return position.countries.at(*tile.force_country()).relationship_group;
}

} // namespace

void recalculate_morale(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                        const CombatCountrySnapshot& country) {
    unit.morale = effective_morale(unit, definitions, country);
}

void advance_morale_turn(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                         const CombatCountrySnapshot& country) {
    auto changed = unit;
    if (changed.morale_duration > 0) {
        --changed.morale_duration;
        if (changed.morale_duration == 0) changed.base_morale = 0;
    }
    recalculate_morale(changed, definitions, country);
    unit = changed;
}

void set_morale(CombatUnitSnapshot& unit, const CombatDefinitions& definitions, std::int32_t value) {
    auto effective = value;
    if (value < 0 && commander_has_skill(definitions, unit, 3)) effective = 0;
    unit.base_morale = value;
    unit.morale_duration = 3;
    unit.morale = effective;
}

void add_morale(CombatUnitSnapshot& unit, const CombatDefinitions& definitions, std::int32_t change) {
    set_morale(unit, definitions, std::clamp(add_word(unit.base_morale, change), -3, 1));
}

bool set_morale_situation(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                          const CombatCountrySnapshot& country, std::int32_t situation) {
    if (unit.morale_situation == situation) return false;
    auto changed = unit;
    changed.morale_situation = situation;
    recalculate_morale(changed, definitions, country);
    unit = changed;
    return true;
}

bool has_opposed_enemies(const CombatSnapshot& position, std::int32_t id) {
    const auto& source = checked_tile(position, id);
    if (!source.force_country()) return false;
    const int src_country = *source.force_country();
    const auto source_group = group(position, source);
    const auto neighbors = position.grid.neighbors(id);
    const bool use_dip = uses_theater_diplomacy(position);
    auto is_enemy = [&](const CombatTileSnapshot& t) {
        if (!t.unit) return false;
        if (use_dip) return t.force_country() && countries_hostile(position, src_country, *t.force_country());
        return group(position, t) != source_group;
    };
    for (std::size_t direction = 0; direction < 3; ++direction) {
        const auto first = neighbors[direction];
        const auto opposite = neighbors[direction + 3];
        if (first < 0 || opposite < 0) continue;
        const auto& left = position.tiles.at(static_cast<std::size_t>(first));
        const auto& right = position.tiles.at(static_cast<std::size_t>(opposite));
        if (is_enemy(left) && is_enemy(right)) {
            return true;
        }
    }
    return false;
}

bool is_surrounded(const CombatSnapshot& position, std::int32_t id) {
    const auto& source = checked_tile(position, id);
    if (!source.force_country()) return false;
    const auto source_group = group(position, source);
    for (const auto neighbor : position.grid.neighbors(id)) {
        if (neighbor < 0) continue;
        const auto& tile = position.tiles.at(static_cast<std::size_t>(neighbor));
        if (!tile.active) continue;
        if (!tile.force_country()) return false;
        if (!tile.unit) return false;
        if (uses_theater_diplomacy(position)) {
            if (!countries_hostile(position, *source.force_country(), *tile.force_country())) return false;
        } else {
            const auto neighbor_group = group(position, tile);
            if (neighbor_group == source_group || neighbor_group == 4) return false;
        }
    }
    // Matches the original vacuous success when every neighbor is absent or
    // inactive; do not add an invented minimum number of enclosing units.
    return true;
}

std::vector<std::int32_t> update_neighbor_morale(CombatSnapshot& position,
                                               const CombatDefinitions& definitions, std::int32_t id) {
    (void)checked_tile(position, id);
    const auto neighbors = position.grid.neighbors(id);
    std::vector<std::int32_t> affected{id};
    for (const auto neighbor : neighbors) if (neighbor >= 0) affected.push_back(neighbor);
    std::vector<std::pair<std::int32_t, CombatUnitSnapshot>> pending;
    std::vector<std::int32_t> changed;
    for (const auto candidate : affected) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(candidate));
        if (!tile.unit) continue;
        std::int32_t situation = 0;
        if (is_surrounded(position, candidate)) situation = 2;
        else if (has_opposed_enemies(position, candidate) && !is_connected_trench_line(position, candidate)) situation = 1;
        if (tile.unit->morale_situation == situation) continue;
        if (!tile.force_country()) throw std::invalid_argument("Cannot refresh morale of unit without country");
        auto unit = *tile.unit;
        set_morale_situation(unit, definitions, position.countries.at(*tile.force_country()), situation);
        pending.emplace_back(candidate, unit);
        changed.push_back(candidate);
    }
    for (const auto& [candidate, unit] : pending) position.tiles.at(static_cast<std::size_t>(candidate)).unit = unit;
    return changed;
}

} // namespace ew4::rules
