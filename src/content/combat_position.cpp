#include "content/combat_position.hpp"
#include "reference/binary.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace ew4::content {
namespace {
using namespace rules;
namespace binary = reference::binary;

int byte(std::byte value) { return std::to_integer<int>(value); }

bool has_skill(const CombatUnitSnapshot& unit, const CombatCatalog& catalog, int skill) {
    if (!unit.commander) return false;
    const auto& commander = *unit.commander;
    const auto& skills = catalog.definitions.commanders.at(commander.definition_id).skills;
    for (int index = 0; index < commander.active_skill_count; ++index) {
        if (skills.at(static_cast<std::size_t>(index)) == skill) return true;
    }
    return false;
}

int checked_int(std::int64_t value, const char* field) {
    if (value < std::numeric_limits<std::int32_t>::min() || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::invalid_argument(std::string("Unsupported overflow in ") + field);
    }
    return static_cast<int>(value);
}

void rescale_strength(CombatUnitSnapshot& unit, int maximum) {
    if (unit.maximum_strength <= 0 || maximum <= 0 || unit.strength < 0) {
        throw std::invalid_argument("Invalid strength for original load conversion");
    }
    if (unit.maximum_strength != maximum) {
        // Preserve both original truncations. Combining ratios loses the
        // observed load-only HP loss. Reject overflow instead of C++ UB.
        const auto product = checked_int(std::int64_t{unit.strength} * maximum, "strength conversion");
        unit.strength = product / unit.maximum_strength;
        unit.maximum_strength = maximum;
    }
    unit.strength = std::min(unit.strength, maximum);
}

int commander_movement(const CombatUnitSnapshot& unit, const CombatCatalog& catalog, ArmyCategory category) {
    const auto& general = *unit.commander;
    std::int64_t bonus = general.abilities[6];
    if (category == ArmyCategory::navy) {
        bonus = has_skill(unit, catalog, 18) ? 1 : 0;
    } else if (category == ArmyCategory::artillery && has_skill(unit, catalog, 6)) {
        bonus += 2;
    }
    for (const auto id : general.items) {
        if (id < 0) continue;
        const auto& item = catalog.definitions.items.at(id);
        if (item.function == 9 && (item.target_category == -1 || item.target_category == static_cast<int>(category))) {
            bonus += item.value;
        }
    }
    return checked_int(bonus, "commander movement");
}

CombatUnitSnapshot initialize_unit(const reference::ArmyRecord& record, const reference::CountryRecord& country,
                                   const CombatCatalog& catalog) {
    const auto* profile = catalog.find_army(country.army_country_name(), record.type_index(), record.grade());
    if (!profile) throw std::invalid_argument("Army definition absent for country/type/grade");
    const auto& definition = catalog.definitions.armies.at(profile->definition_index);
    CombatUnitSnapshot unit{profile->definition_index, record.stored_strength(), record.stored_max_strength(),
                            binary::i8(record.raw[14]), binary::i8(record.raw[12]), binary::i8(record.raw[27]), {}};
    unit.movement = binary::i8(record.raw[13]);
    if (byte(record.raw[23]) > 1) throw std::invalid_argument("Invalid saved attack flag");
    unit.attack_blocked = byte(record.raw[23]) != 0;
    unit.damage_experience = record.damage_experience();
    rescale_strength(unit, profile->base_strength);
    if (record.commander_id() >= 0) {
        if (byte(record.raw[18]) != 0) throw std::invalid_argument("HQ commander source is not implemented");
        const int id = record.commander_id();
        unit.commander = catalog.make_scenario_commander(id);
        // Frozen ARM64 0x18f220. Rank 2 really gives 25, rank 3 gives 20.
        constexpr std::array<int, 15> rank_strength{5, 10, 25, 20, 28, 36, 44, 54, 64, 74, 86, 98, 110, 125, 150};
        const int rank = catalog.commander_profiles.at(id).rank;
        if (rank < 0 || rank >= static_cast<int>(rank_strength.size())) throw std::invalid_argument("Commander rank outside HP table");
        const int maximum = checked_int(std::int64_t{profile->base_strength} + rank_strength.at(static_cast<std::size_t>(rank)), "commander HP");
        rescale_strength(unit, maximum);
    }
    // Attachment resets any positive movement to the full definition value,
    // even with no commander. Spent or negative saved movement is not refilled.
    if (unit.movement > 0) {
        unit.movement = profile->movement;
        if (unit.movement > 0 && unit.commander) {
            unit.movement = checked_int(std::int64_t{unit.movement} + commander_movement(unit, catalog, definition.category), "unit movement");
        }
    }
    unit.movement = std::max(unit.movement, 0);
    // The separate runtime modifier at +0x48 starts at zero on load. Its later
    // action consumers are not implemented here. Country +176 is used without
    // inventing an economic meaning for that serialized field.
    if (binary::i8(record.raw[15]) <= 2) {
        const int country_modifier = binary::i32(country.base, 176);
        int penalty = 0;
        if (country_modifier > 1 && !has_skill(unit, catalog, 22)) penalty = std::max(1 - country_modifier, -3);
        unit.morale = std::max(unit.morale + penalty, -3);
    }
    if (unit.morale < 0 && has_skill(unit, catalog, 3)) unit.morale = 0;
    return unit;
}

void initialize_terrain(CombatTileSnapshot& tile, const std::array<std::byte, 12>& cell, const CombatCatalog& catalog) {
    tile.terrain_id = byte(cell[0]);
    const int first_type = catalog.definitions.terrain_type_by_id.at(tile.terrain_id);
    tile.movement_cost = catalog.terrain_movement.at(first_type);
    const int second_id = byte(cell[4]);
    if (second_id == 11) return; // Original no-secondary-layer branch leaves vegetation zero.
    const int second_type = catalog.definitions.terrain_type_by_id.at(second_id);
    const auto variant_count = [&](int id, std::byte variant) {
        return catalog.terrain_variant_counts.at(id).at(static_cast<std::size_t>(byte(variant)));
    };
    if (first_type == 3 && second_type == 3) {
        const auto count = std::int64_t{variant_count(tile.terrain_id, cell[1])} + variant_count(second_id, cell[5]);
        tile.vegetation = count > 2 ? 2 : 1;
        tile.movement_cost = catalog.terrain_movement.at(count > 2 ? 3 : 2);
    } else {
        tile.movement_cost = std::max(tile.movement_cost, catalog.terrain_movement.at(second_type));
        int count = 0;
        if (first_type == 3) count = variant_count(tile.terrain_id, cell[1]);
        else if (second_type == 3) count = variant_count(second_id, cell[5]);
        if (count > 2) tile.vegetation = 2;
        else if (count > 0) tile.vegetation = 1;
    }
}
} // namespace

rules::CombatSnapshot initialize_combat_snapshot(const reference::BattleData& battle, const reference::WorldMap& world,
                                                const CombatCatalog& catalog) {
    reference::validate_battle_references(battle, world);
    CombatSnapshot result{{world.width, world.height}, {}, {}};
    result.tiles.resize(static_cast<std::size_t>(result.grid.tile_count()));
    for (std::size_t id = 0; id < world.cells.size(); ++id) {
        try { initialize_terrain(result.tiles[id], world.cells[id], catalog); }
        catch (const std::exception& error) {
            throw std::invalid_argument("World tile " + std::to_string(id) + ": " + error.what());
        }
    }
    for (std::size_t id = 0; id < battle.countries.size(); ++id) {
        const auto& record = battle.countries[id];
        const float defense = std::bit_cast<float>(binary::u32(record.base, 60));
        if (!std::isfinite(defense)) throw std::invalid_argument("Nonfinite country defense bonus");
        result.countries.emplace(checked_int(static_cast<std::int64_t>(id), "country key"),
                                 CombatCountrySnapshot{binary::i32(record.base, 16), record.control_word() != 0, defense});
    }
    const auto& header = battle.header;
    for (int y = 0; y < header.height(); ++y) {
        for (int x = 0; x < header.width(); ++x) {
            const int id = (header.origin_y() + y) * world.width + header.origin_x() + x;
            auto& tile = result.tiles.at(static_cast<std::size_t>(id));
            tile.active = true;
            const int owner = battle.ownership.at(static_cast<std::size_t>(y * header.width() + x));
            if (owner < -1) throw std::invalid_argument("Unclassified negative ownership value");
            if (owner >= 0) tile.country = owner;
        }
    }
    for (const auto& overlay : battle.tile_overlays) {
        auto& tile = result.tiles.at(static_cast<std::size_t>(overlay.tile_id()));
        const int construction = byte(overlay.raw[4]);
        const int level = byte(overlay.raw[5]);
        if (construction != 255) {
            const auto& levels = catalog.definitions.construction_avoid.at(construction);
            if (level < 1 || static_cast<std::size_t>(level) > levels.size()) throw std::invalid_argument("Invalid construction level");
            tile.construction = ConstructionSnapshot{construction, level};
        }
        const int installation = byte(overlay.raw[9]);
        if (installation != 255) {
            if (!catalog.definitions.installation_penalties.contains(installation)) throw std::invalid_argument("Missing installation definition");
            tile.installation = installation;
        }
    }
    for (const auto& record : battle.armies) {
        auto& tile = result.tiles.at(static_cast<std::size_t>(record.tile_id()));
        if (!tile.country) throw std::invalid_argument("Army on a tile without a country");
        try { tile.unit = initialize_unit(record, battle.countries.at(static_cast<std::size_t>(*tile.country)), catalog); }
        catch (const std::exception& error) {
            throw std::invalid_argument("Army tile " + std::to_string(record.tile_id()) + ": " + error.what());
        }
    }
    return result;
}
} // namespace ew4::content
