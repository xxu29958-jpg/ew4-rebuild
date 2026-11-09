#include "rules/combat_inputs.hpp"
#include "content/combat_catalog.hpp"

#include <bit>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;

template<class T> T read(std::istream& stream) {
    T value;
    if (!(stream >> value)) throw std::runtime_error("Truncated or malformed query fixture");
    return value;
}

void expect(std::istream& stream, const char* label) {
    if (read<std::string>(stream) != label) throw std::runtime_error(std::string("Expected fixture section ") + label);
}

int section(std::istream& stream, const char* label) {
    expect(stream, label);
    const int count = read<int>(stream);
    if (count < 0 || count > 100000) throw std::runtime_error("Invalid fixture section size");
    return count;
}

DefensePenalties penalties(std::istream& stream) {
    DefensePenalties result;
    for (auto& value : result) value = read<int>(stream);
    return result;
}

void equal(bool condition, const std::string& label, int tile) {
    if (!condition) throw std::runtime_error(label + " diverged at tile " + std::to_string(tile));
}
} // namespace

void verify_query_fixture(const char* path, const char* catalog_path) {
    std::ifstream stream(path);
    if (!stream) throw std::runtime_error("Private original query fixture not found");
    expect(stream, "EW4-COMBAT-QUERY");
    if (read<int>(stream) != 2) throw std::runtime_error("Query fixture version 2 requires distinct country identities");
    expect(stream, "GRID");
    const int width = read<int>(stream);
    const int height = read<int>(stream);
    CombatSnapshot state{{width, height}, {}, {}};
    state.tiles.resize(static_cast<std::size_t>(state.grid.tile_count()));
    CombatDefinitions data;
    std::map<int, std::string> army_countries;
    for (int count = section(stream, "TERRAIN_TYPES"); count > 0; --count) {
        const int id = read<int>(stream);
        data.terrain_penalties.emplace(id, penalties(stream));
    }
    for (int count = section(stream, "TERRAIN_IDS"); count > 0; --count) {
        const int id = read<int>(stream);
        data.terrain_type_by_id.emplace(id, read<int>(stream));
    }
    for (int count = section(stream, "CONSTRUCTIONS"); count > 0; --count) {
        const int id = read<int>(stream);
        const int levels = read<int>(stream);
        if (levels < 0 || levels > 100) throw std::runtime_error("Invalid building level count");
        std::vector<int> avoid;
        for (int level = 0; level < levels; ++level) avoid.push_back(read<int>(stream));
        data.construction_avoid.emplace(id, std::move(avoid));
    }
    for (int count = section(stream, "INSTALLATIONS"); count > 0; --count) {
        const int id = read<int>(stream);
        data.installation_penalties.emplace(id, penalties(stream));
    }
    for (int count = section(stream, "COMMANDERS"); count > 0; --count) {
        const int id = read<int>(stream);
        CommanderDefinition general;
        for (auto& skill : general.skills) skill = read<int>(stream);
        data.commanders.emplace(id, general);
    }
    for (int count = section(stream, "ITEMS"); count > 0; --count) {
        const int id = read<int>(stream);
        ItemDefinition item;
        item.function = read<int>(stream);
        item.value = read<int>(stream);
        item.target_category = read<int>(stream);
        data.items.emplace(id, item);
    }
    for (int count = section(stream, "ARMIES"); count > 0; --count) {
        ArmyDefinition army;
        army.type = read<int>(stream);
        army.category = static_cast<ArmyCategory>(read<int>(stream));
        army.grade = read<int>(stream);
        army.minimum_attack = read<int>(stream);
        army.maximum_attack = read<int>(stream);
        army.weapon = read<int>(stream);
        army.minimum_range = read<int>(stream);
        army.maximum_range = read<int>(stream);
        data.armies.push_back(army);
    }
    for (int count = section(stream, "COUNTRIES"); count > 0; --count) {
        const int id = read<int>(stream);
        const int relationship_group = read<int>(stream);
        const bool ai = read<bool>(stream);
        if (!state.countries.emplace(id, CombatCountrySnapshot{relationship_group, ai, read<float>(stream)}).second) {
            throw std::runtime_error("Duplicate country identity in query fixture");
        }
        army_countries.emplace(id, read<std::string>(stream));
    }
    for (int count = section(stream, "TILES"); count > 0; --count) {
        const int id = read<int>(stream);
        auto& tile = state.tiles.at(static_cast<std::size_t>(id));
        tile.active = read<bool>(stream);
        tile.terrain_id = read<int>(stream);
        tile.vegetation = read<int>(stream);
        const int country = read<int>(stream);
        if (country >= 0) tile.country = country;
        const int construction = read<int>(stream);
        const int level = read<int>(stream);
        if (construction >= 0) tile.construction = ConstructionSnapshot{construction, level};
        const int installation = read<int>(stream);
        if (installation >= 0) tile.installation = installation;
    }
    for (int count = section(stream, "UNITS"); count > 0; --count) {
        const int id = read<int>(stream);
        CombatUnitSnapshot unit;
        unit.definition_index = read<std::size_t>(stream);
        unit.strength = read<int>(stream);
        unit.maximum_strength = read<int>(stream);
        unit.morale = read<int>(stream);
        unit.veteran_level = read<int>(stream);
        unit.fort_cooldown = read<int>(stream);
        const int commander = read<int>(stream);
        if (commander >= 0) {
            CommanderSnapshot general;
            general.definition_id = commander;
            general.active_skill_count = read<int>(stream);
            for (auto& ability : general.abilities) ability = read<int>(stream);
            for (auto& item : general.items) item = read<int>(stream);
            unit.commander = general;
        }
        state.tiles.at(static_cast<std::size_t>(id)).unit = unit;
    }
    if (catalog_path) {
        std::ifstream catalog_stream(catalog_path);
        if (!catalog_stream) throw std::runtime_error("Private combat catalog not found");
        const auto catalog = ew4::content::read_combat_catalog(catalog_stream);
        for (auto& tile : state.tiles) {
            if (!tile.unit) continue;
            if (!tile.country) throw std::runtime_error("Observed unit has no country");
            auto& unit = *tile.unit;
            const auto& observed = data.armies.at(unit.definition_index);
            const auto* loaded = catalog.find_army(army_countries.at(*tile.country), observed.type, observed.grade);
            if (!loaded) throw std::runtime_error("Observed army missing from loaded catalog");
            unit.definition_index = loaded->definition_index;
            if (unit.commander) {
                const auto initial = catalog.make_scenario_commander(unit.commander->definition_id);
                if (initial.abilities != unit.commander->abilities || initial.items != unit.commander->items
                    || initial.active_skill_count != unit.commander->active_skill_count) {
                    throw std::runtime_error("Scenario commander initialization differs from original query");
                }
            }
        }
        // All subsequent damage-input queries consume independently loaded XML
        // definitions; none use the captured definition values as implementation.
        data = catalog.definitions;
    }
    const auto units = section(stream, "UNIT_CHECKS");
    for (int count = 0; count < units; ++count) {
        const int id = read<int>(stream);
        const auto input = resolve_damage_unit(state, data, id);
        equal(input.minimum_attack == read<int>(stream), "Minimum attack", id);
        equal(input.maximum_attack == read<int>(stream), "Maximum attack", id);
        equal(damage_roll_count(input) == read<int>(stream), "Roll count", id);
        equal(input.equipment_attack == read<int>(stream), "Equipment attack", id);
        equal(input.equipment_defense == read<int>(stream), "Equipment defense", id);
        equal(input.adjacent_attack == read<int>(stream), "Adjacent attack", id);
        equal(input.adjacent_defense == read<int>(stream), "Adjacent defense", id);
    }
    const auto reductions = section(stream, "DEFENSE_CHECKS");
    for (int count = 0; count < reductions; ++count) {
        const int id = read<int>(stream);
        const auto category = static_cast<ArmyCategory>(read<int>(stream));
        const bool ignore = read<bool>(stream);
        const auto observed = read<float>(stream);
        const auto actual = tile_defense_reduction(state, data, id, category, ignore);
        equal(std::bit_cast<std::uint32_t>(actual) == std::bit_cast<std::uint32_t>(observed),
              "Exact float defense reduction", id);
    }
    const auto neighbors = section(stream, "NEIGHBOR_CHECKS");
    for (int count = 0; count < neighbors; ++count) {
        const int id = read<int>(stream);
        std::array<int, 6> observed;
        for (auto& neighbor : observed) neighbor = read<int>(stream);
        equal(state.grid.neighbors(id) == observed, "Ordered neighbors", id);
    }
    const auto distances = section(stream, "DISTANCE_CHECKS");
    for (int count = 0; count < distances; ++count) {
        const int from = read<int>(stream);
        const int to = read<int>(stream);
        equal(state.grid.distance(from, to) == read<int>(stream), "Hex distance", from);
    }
    expect(stream, "END");
    std::string extra;
    if (stream >> extra) throw std::runtime_error("Trailing query fixture records");
    if (units == 0 || reductions == 0 || neighbors == 0 || distances == 0) {
        throw std::runtime_error("Query fixture did not exercise all required consumers");
    }
    std::cout << "Original queries matched: " << units << " units, " << reductions
              << " defense values, " << neighbors << " neighbor sets, " << distances << " distances\n";
}
