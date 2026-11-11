#include "content/combat_position.hpp"
#include "reference/binary.hpp"
#include "rules/morale.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/commander_quote.hpp"
#include "rules/unit_turn.hpp"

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

int checked_int(std::int64_t value, const char* field) {
    if (value < std::numeric_limits<std::int32_t>::min() || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::invalid_argument(std::string("Unsupported overflow in ") + field);
    }
    return static_cast<int>(value);
}

CombatUnitSnapshot initialize_unit(const reference::ArmyRecord& record, const reference::CountryRecord& country,
                                   const CombatCatalog& catalog) {
    const auto* profile = catalog.find_army(country.army_country_name(), record.type_index(), record.grade());
    if (!profile) throw std::invalid_argument("Army definition absent for country/type/grade");
    CombatUnitSnapshot unit{profile->definition_index, record.stored_strength(), record.stored_max_strength(),
                            binary::i8(record.raw[14]), binary::i8(record.raw[12]), binary::i8(record.raw[27]), {}};
    unit.movement = binary::i8(record.raw[13]);
    if (byte(record.raw[23]) > 1) throw std::invalid_argument("Invalid saved attack flag");
    unit.attack_blocked = byte(record.raw[23]) != 0;
    unit.damage_experience = record.damage_experience();
    unit.base_morale = binary::i8(record.raw[14]);
    unit.morale_duration = binary::i8(record.raw[15]);
    unit.transported = byte(record.raw[22]) != 0;
    unit.fire = binary::i8(record.raw[31]);
    unit.recovery_requested = byte(record.raw[24]) != 0;
    unit.behavior = byte(record.raw[20]);
    unit.pending_behavior = byte(record.raw[30]);
    unit.behavior_round = binary::i16(record.raw,28);
    unit.objective = binary::i8(record.raw[19]);
    unit.death_event = binary::i8(record.raw[26]);
    unit.facing_positive = byte(record.raw[21]) != 0;
    unit.attack_available_cached = byte(record.raw[25]) != 0;
    if (record.commander_id() >= 0 && byte(record.raw[18]) != 0) {
        throw std::invalid_argument("HQ commander source is not implemented");
    }
    attach_scenario_commander(unit, catalog.definitions, record.commander_id());
    unit.movement = std::max(unit.movement, 0);
    // Neighborhood situation starts at zero on original load. Reuse the same
    // writer as live morale changes, including duration and skill exemptions.
    CombatCountrySnapshot morale_country{};
    morale_country.morale_pressure = binary::i32(country.base, 176);
    recalculate_morale(unit, catalog.definitions, morale_country);
    return unit;
}

void initialize_terrain(CombatTileSnapshot& tile, const std::array<std::byte, 12>& cell, const CombatCatalog& catalog) {
    tile.terrain_id = byte(cell[0]);
    tile.river_edges = static_cast<std::uint8_t>(byte(cell[8]));
    tile.sea_blocked_edges = static_cast<std::uint8_t>(byte(cell[9]));
    const int first_type = catalog.definitions.terrain_type_by_id.at(tile.terrain_id);
    tile.movement_cost = catalog.definitions.terrain_movement.at(first_type);
    const int second_id = byte(cell[4]);
    if (second_id == 11) return; // Original no-secondary-layer branch leaves vegetation zero.
    const int second_type = catalog.definitions.terrain_type_by_id.at(second_id);
    const auto variant_count = [&](int id, std::byte variant) {
        return catalog.terrain_variant_counts.at(id).at(static_cast<std::size_t>(byte(variant)));
    };
    if (first_type == 3 && second_type == 3) {
        const auto count = std::int64_t{variant_count(tile.terrain_id, cell[1])} + variant_count(second_id, cell[5]);
        tile.vegetation = count > 2 ? 2 : 1;
        tile.movement_cost = catalog.definitions.terrain_movement.at(count > 2 ? 3 : 2);
    } else {
        tile.movement_cost = std::max(tile.movement_cost, catalog.definitions.terrain_movement.at(second_type));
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
                                 CombatCountrySnapshot{binary::i32(record.base, 16), record.control_word() != 0, defense, binary::i32(record.base, 176)});
        result.countries.at(static_cast<int>(id)).survival_mode = binary::i32(record.base, 20);
        result.countries.at(static_cast<int>(id)).name = record.country_name();
        auto& country = result.countries.at(static_cast<int>(id));
        country.army_country_name = record.army_country_name();
        for (std::size_t type = 0; type < country.army_technology.size(); ++type) {
            country.army_technology[type] = binary::i32(record.base, 68 + type * 4);
        }
        country.transport_technology = binary::i32(record.base, 168);
        country.headquarters_deployment_capacity = std::min(binary::i32(record.base, 172), 6);
        country.resources = {record.money(),record.industry(),record.food()};
        country.income_multiplier = std::bit_cast<float>(binary::u32(record.base,56));
        if (!std::isfinite(country.income_multiplier)) throw std::invalid_argument("Nonfinite country income multiplier");
        country.income_technology = {binary::i32(record.base,160),binary::i32(record.base,164),binary::i32(record.base,156)};
        if (record.saved_extension) {
            result.countries.at(static_cast<int>(id)).capture_warning_issued = byte((*record.saved_extension)[247]) != 0;
            const auto& extra = *record.saved_extension;
            for (std::size_t slot = 0; slot < country.card_cooldowns.size(); ++slot) {
                country.card_cooldowns[slot] = binary::i32(extra,56 + slot * 4);
            }
            country.turn_started = byte(extra[245]) != 0;
            country.turn_flag78 = byte(extra[246]) != 0;
            country.elimination_reported = byte(extra[244]) != 0;
        }
    }
    const auto& header = battle.header;
    for (int y = 0; y < header.height(); ++y) {
        for (int x = 0; x < header.width(); ++x) {
            const int id = (header.origin_y() + y) * world.width + header.origin_x() + x;
            auto& tile = result.tiles.at(static_cast<std::size_t>(id));
            tile.active = true;
            const int owner = battle.ownership.at(static_cast<std::size_t>(y * header.width() + x));
            if (owner < -1) throw std::invalid_argument("Unclassified negative ownership value");
            if (owner >= 0) {
                tile.country = owner;
                result.countries.at(owner).territory_order.push_back(id);
            }
        }
    }
    for (const auto& overlay : battle.tile_overlays) {
        auto& tile = result.tiles.at(static_cast<std::size_t>(overlay.tile_id()));
        tile.objective = byte(overlay.raw[10]);
        tile.capture_event = binary::i8(overlay.raw[11]);
        for (std::size_t index = 0; index < tile.bridge_edges.size(); ++index) {
            tile.bridge_edges[index] = static_cast<std::uint8_t>(byte(overlay.raw[12 + index]));
        }
        const int construction = byte(overlay.raw[4]);
        const int level = byte(overlay.raw[5]);
        if (construction != 255) {
            const auto& levels = catalog.definitions.construction_avoid.at(construction);
            if (level < 1 || static_cast<std::size_t>(level) > levels.size()) throw std::invalid_argument("Invalid construction level");
            tile.construction = ConstructionSnapshot{construction, level, binary::i8(overlay.raw[8]), byte(overlay.raw[15]) != 0, byte(overlay.raw[6])};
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
        try {
            tile.unit = initialize_unit(record, battle.countries.at(static_cast<std::size_t>(*tile.country)), catalog);
            tile.unit->identity = allocate_unit_identity(result);
        }
        catch (const std::exception& error) {
            throw std::invalid_argument("Army tile " + std::to_string(record.tile_id()) + ": " + error.what());
        }
    }
    for (const auto& record : battle.tile_states) {
        result.tiles.at(static_cast<std::size_t>(record.tile_id())).fire = binary::i32(record.raw, 4);
    }
    for (auto& [id, country] : result.countries) {
        const auto& extra = battle.countries.at(static_cast<std::size_t>(id)).saved_extension;
        if (extra) {
            for (std::size_t slot = 0; slot < country.initial_commanders->size(); ++slot)
                country.initial_commanders->at(slot) = binary::i32(*extra, slot * 4);
            bool empty_slot_seen = false;
            for (std::size_t slot = 0; slot < CombatCountrySnapshot::headquarters_deployment_limit; ++slot) {
                const int commander = binary::i32(*extra, 32 + slot * 4);
                if (commander == -1) {
                    empty_slot_seen = true;
                    continue;
                }
                auto& deployed = *country.headquarters_deployments;
                if (empty_slot_seen || !catalog.definitions.commanders.contains(commander) ||
                    std::find(deployed.begin(), deployed.end(), commander) != deployed.end())
                    throw std::invalid_argument("Invalid saved headquarters deployment list");
                deployed.push_back(commander);
            }
        } else {
            country.initial_commanders = initial_country_commanders(result, catalog.definitions, id);
        }
    }
    return result;
}
rules::BattleRulesContext initialize_battle_rules(const reference::BattleData& battle, int game_mode, int round) {
    rules::BattleRulesContext result{game_mode, round, battle.header.words[12], battle.header.words[11], {}};
    for (const auto& raw : battle.unresolved_108) {
        rules::TavernSnapshot tavern;
        tavern.count = binary::i32(raw,100);
        tavern.tile = binary::i32(raw,104);
        if (tavern.count < 0 || tavern.count > 5) throw std::invalid_argument("Invalid tavern offer count");
        if (tavern.tile < 0) throw std::invalid_argument("Negative tavern tile");
        for (std::size_t index = 0; index < tavern.offers.size(); ++index) {
            const auto offset = index * 20;
            tavern.offers[index] = {binary::i32(raw,offset), binary::i32(raw,offset + 4),
                binary::i32(raw,offset + 8), binary::i32(raw,offset + 12), binary::i32(raw,offset + 16)};
        }
        const auto found = std::find_if(result.taverns.begin(),result.taverns.end(),
            [&](const auto& existing) { return existing.tile == tavern.tile; });
        if (found == result.taverns.end()) result.taverns.push_back(tavern);
        else *found = tavern; // Get-or-create by tile; duplicate load overwrites in place.
    }
    for (const auto& raw : battle.unresolved_44) {
        rules::TriggerEventSnapshot event;
        event.id = binary::i32(raw,0);
        event.trigger_kind = binary::i32(raw,4);
        event.effect = binary::i32(raw,8);
        event.condition_word = binary::i32(raw,12);
        event.dialogue_id = binary::i32(raw,16);
        event.target_tile = binary::i32(raw,20);
        for (std::size_t index = 0; index < event.country_name.size(); ++index) {
            event.country_name[index] = static_cast<char>(byte(raw[24 + index]));
        }
        event.consumed = byte(raw[40]) != 0;
        // Original insertion updates selected fields of an existing ID only.
        const auto found = std::find_if(result.events.begin(),result.events.end(),
            [&](const auto& existing) { return existing.id == event.id; });
        if (found == result.events.end()) result.events.push_back(event);
        else {
            found->trigger_kind = event.trigger_kind;
            found->effect = event.effect;
            found->condition_word = event.condition_word;
            found->dialogue_id = event.dialogue_id;
            const auto terminator = std::find(event.country_name.begin(),event.country_name.end(),'\0');
            if (terminator == event.country_name.end()) {
                throw std::invalid_argument("Unterminated duplicate event country name");
            }
            // Native strcpy updates through the terminator, retaining the old
            // record's trailing bytes. Preserve those bytes for diagnostics.
            std::copy(event.country_name.begin(),terminator + 1,found->country_name.begin());
        }
    }
    return result;
}
rules::BattleTurnCursor initialize_battle_turn_cursor(const reference::SavedBattle& saved) {
    const auto index = saved.header.current_country_index;
    if (index >= saved.battle.countries.size() || index > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("Saved current country index is outside the country records");
    }
    return rules::BattleTurnCursor{static_cast<std::int32_t>(index)};
}
} // namespace ew4::content
