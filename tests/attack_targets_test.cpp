#include "content/combat_position.hpp"
#include "rules/attack_targets.hpp"
#include "file_bytes.hpp"

#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace ew4;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void embedded() {
    rules::CombatDefinitions definitions;
    definitions.armies.push_back({0, rules::ArmyCategory::infantry, 0, 1, 5, 0, 1, 1});
    rules::CombatSnapshot position{{5, 5}, std::vector<rules::CombatTileSnapshot>(25),
        {{0, {1, false, 0}}, {1, {2, true, 0}}, {2, {1, false, 0}}, {3, {4, true, 0}}}};
    for (const auto id : {2, 6, 7, 11, 12, 13, 17, 22}) {
        auto& tile = position.tiles[id];
        tile.active = true;
        tile.country = 1;
        tile.unit = rules::CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
    }
    position.tiles[12].country = 0;
    position.tiles[7].country = 2;
    position.tiles[13].country = 3;
    auto& source = *position.tiles[12].unit;
    auto targets = [&] { return rules::attack_targets(position, definitions, 12); };
    const std::vector<std::int32_t> adjacent{6, 11, 13, 17};
    require(targets() == adjacent, "Enemy groups, neutral group or row-major order differ");
    require(rules::has_available_action(position, 12), "Zero movement incorrectly prevents attack action");
    require(rules::attack_range_allows(position, definitions, 12, 12, 7), "Range helper incorrectly filters allies");
    require(!rules::attack_range_allows(position, definitions, 12, 12, 22), "Out-of-range target accepted");
    require(rules::attack_range_allows(position, definitions, 12, 17, 22), "Hypothetical origin not used");
    require(!rules::attack_range_allows(position, definitions, 12, 12, 18), "Empty target accepted");
    position.tiles[11].active = false;
    require(targets() == adjacent, "Added an active-area filter absent from the original generator");
    definitions.armies[0].maximum_range = 2;
    require(targets() == std::vector<std::int32_t>({2, 6, 11, 13, 17, 22}), "Inclusive outer range or ordering differs");
    definitions.armies[0].minimum_range = 2;
    require(targets() == std::vector<std::int32_t>({2, 22}), "Minimum range ignored");
    source.fort_cooldown = 1;
    require(targets().empty() && !rules::has_available_action(position, 12), "Non-fort cooldown ignored");
    source.movement = 5;
    require(rules::has_available_action(position, 12), "Movement availability lost during cooldown");
    source.fort_cooldown = -1;
    source.attack_blocked = true;
    require(targets().empty() && rules::has_available_action(position, 12), "Attack flag incorrectly blocks movement");
    source.movement = 0;
    require(!rules::has_available_action(position, 12), "Spent action remains available");
    source.attack_blocked = false;
    source.morale = -3;
    require(targets().empty(), "Morale -3 allowed to attack");
    require(!rules::attack_range_allows(position, definitions, 12, 17, 22), "Planning gate ignored morale");
    require(rules::has_available_action(position, 12), "Original action-indicator morale exception was changed");
    source.morale = -2;
    require(targets() == std::vector<std::int32_t>({2, 22}), "Morale -2 incorrectly prevents attacks");
    require(rules::attack_targets(position, definitions, 0).empty() && !rules::has_available_action(position, 0), "Empty source allowed");
    position.tiles[2].country.reset();
    bool rejected = false;
    try { (void)targets(); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Missing country was silently treated as enemy");
    std::cout << "PASS: range boundaries, groups, ordering, hypothetical origins and action-state gates\n";
}

template<class T> T read(std::istream& stream) {
    T value;
    if (!(stream >> value)) throw std::runtime_error("Malformed attack observation");
    return value;
}
void expect(std::istream& stream, const char* token) {
    require(read<std::string>(stream) == token, std::string("Expected ") + token);
}

void original(char** argv) {
    std::ifstream catalog_stream(argv[1]);
    const auto catalog = content::read_combat_catalog(catalog_stream);
    const auto world = reference::read_world_map(tools::read_file(argv[2]));
    const auto saved = reference::read_saved_battle(tools::read_file(argv[3]));
    const auto position = content::initialize_combat_snapshot(saved.battle, world, catalog);
    std::set<int> occupied;
    for (int id = 0; id < position.grid.tile_count(); ++id) {
        if (position.tiles[id].unit) occupied.insert(id);
    }
    std::ifstream observation(argv[4]);
    expect(observation, "EW4-ATTACK-OBSERVATION");
    require(read<int>(observation) == 1, "Unsupported attack observation version");
    expect(observation, "GRID");
    const int width = read<int>(observation);
    const int height = read<int>(observation);
    require(width == world.width && height == world.height, "World dimensions differ");
    expect(observation, "UNITS");
    const int count = read<int>(observation);
    require(count == static_cast<int>(occupied.size()) && count > 0, "Incomplete observed unit coverage");
    std::set<int> observed;
    int range_count = 0;
    for (int index = 0; index < count; ++index) {
        const int id = read<int>(observation);
        require(occupied.contains(id) && observed.insert(id).second, "Invalid/duplicate observed source");
        const auto label = " at source " + std::to_string(id);
        const auto& tile = position.tiles[id];
        const auto& unit = *tile.unit;
        const auto& country = position.countries.at(*tile.country);
        const auto& definition = catalog.definitions.armies.at(unit.definition_index);
        require(saved.battle.countries.at(*tile.country).country_name() == read<std::string>(observation), "Country differs" + label);
        require(country.relationship_group == read<int>(observation), "Relationship differs" + label);
        require(unit.strength == read<int>(observation), "Strength differs" + label);
        require(unit.movement == read<int>(observation), "Movement differs" + label);
        require(unit.morale == read<int>(observation), "Morale differs" + label);
        require(unit.fort_cooldown == read<int>(observation), "Cooldown differs" + label);
        require(unit.attack_blocked == read<bool>(observation), "Attack flag differs" + label);
        require(definition.minimum_range == read<int>(observation), "Minimum range differs" + label);
        require(definition.maximum_range == read<int>(observation), "Maximum range differs" + label);
        require(rules::has_available_action(position, id) == read<bool>(observation), "Action availability differs" + label);
        expect(observation, "TARGETS");
        const int target_count = read<int>(observation);
        require(target_count >= 0 && target_count <= count, "Invalid target count");
        std::vector<std::int32_t> targets;
        for (int target = 0; target < target_count; ++target) targets.push_back(read<int>(observation));
        require(rules::attack_targets(position, catalog.definitions, id) == targets, "Target list differs" + label);
        expect(observation, "RANGES");
        require(read<int>(observation) == count, "Incomplete range coverage" + label);
        std::set<int> checked_targets;
        for (int target_index = 0; target_index < count; ++target_index) {
            const int target = read<int>(observation);
            require(occupied.contains(target) && checked_targets.insert(target).second, "Duplicate/missing range target");
            const bool expected = read<bool>(observation);
            require(rules::attack_range_allows(position, catalog.definitions, id, id, target) == expected,
                    "Range differs" + label + " target " + std::to_string(target));
            ++range_count;
        }
    }
    expect(observation, "END");
    std::string extra;
    require(!(observation >> extra), "Trailing observation data");
    require(observed == occupied, "Missing observed source");
    std::cout << "PASS: " << count << " original unit states/target vectors and " << range_count << " range queries\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        embedded();
        if (argc == 5) original(argv);
        else if (argc != 1) throw std::invalid_argument("Expected catalog, world, save and observation paths");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
