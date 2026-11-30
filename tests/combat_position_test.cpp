#include "content/combat_position.hpp"
#include "file_bytes.hpp"

#include <bit>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace ew4;

void require(bool condition, const std::string& label) {
    if (!condition) throw std::runtime_error(label);
}

void put(std::span<std::byte> bytes, std::size_t offset, int value, std::size_t count = 4) {
    const auto bits = static_cast<std::uint32_t>(value);
    for (std::size_t index = 0; index < count; ++index) bytes[offset + index] = std::byte((bits >> (8 * index)) & 255);
}

struct Synthetic {
    content::CombatCatalog catalog;
    reference::WorldMap world{3, 2, std::vector<std::array<std::byte, 12>>(6)};
    reference::BattleData battle{};
    Synthetic() {
        catalog.definitions.armies.push_back({0, rules::ArmyCategory::infantry, 0, 1, 5, 0, 1, 1, 100, 6, 1});
        catalog.definitions.army_sets["others"][{0, 0}] = {0};
        catalog.definitions.commander_profiles[900] = {2, 1, 0, {0, 0, 0, 0, 0, 0, 3}, {-1, -1}};
        catalog.definitions.commanders[900] = {{-1, -1, -1, -1}};
        catalog.definitions.terrain_type_by_id = {{0, 0}, {2, 3}, {8, 5}};
        catalog.definitions.terrain_movement = {{0, 3}, {2, 4}, {3, 5}, {5, 7}};
        catalog.terrain_variant_counts = {{0, {1}}, {2, {1, 3}}, {8, {1}}};
        for (auto& cell : world.cells) cell[4] = std::byte{11};
        battle.kind = reference::PayloadKind::scenario;
        battle.header.words = {2, 0, 0, 0, 3, 2};
        battle.countries.resize(2);
        for (auto& country : battle.countries) put(country.base, 16, 7);
        put(battle.countries[1].base, 12, -1);
        battle.ownership = {0, 1, -1, -1, -1, -1};
        battle.armies.resize(1);
        auto& unit = battle.armies[0].raw;
        put(unit, 4, 124, 2);
        put(unit, 6, 125, 2);
        unit[13] = std::byte{1};
        put(unit, 16, 900, 2);
    }
    rules::CombatSnapshot load() const { return content::initialize_combat_snapshot(battle, world, catalog); }
    rules::CombatUnitSnapshot unit() const { return *load().tiles[0].unit; }
};

void rejects(const Synthetic& data, const std::string& expected) {
    try { (void)data.load(); }
    catch (const std::invalid_argument& error) {
        require(std::string(error.what()).find(expected) != std::string::npos, "Rejected for wrong reason: " + std::string(error.what()));
        return;
    }
    throw std::runtime_error("Expected rejection: " + expected);
}

void embedded() {
    for (const auto& [raw, expected] : std::array<std::pair<int, int>, 9>{
             {{-1, -1}, {0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}, {5, 5}, {6, 6}, {9, 6}}}) {
        Synthetic capacity;
        put(capacity.battle.countries[0].base, 172, raw);
        put(capacity.battle.countries[1].base, 172, 3);
        const auto position = capacity.load();
        require(position.countries.at(0).headquarters_deployment_capacity == expected &&
                    position.countries.at(1).headquarters_deployment_capacity == 3,
                "Original country deployment capacity offset, signed value or upper clamp differs");
    }
    {
        Synthetic economy;
        auto& country = economy.battle.countries[0];
        put(country.base,0,777);put(country.base,4,888);put(country.base,8,999);
        put(country.base,56,0x3fa00000); // float32 1.25, independent of runtime conversion.
        put(country.base,156,1);put(country.base,160,3);put(country.base,164,2);
        for (int type = 0; type < 22; ++type) put(country.base,68 + 4 * type,type - 1);
        put(country.base,168,3);
        economy.catalog.definitions.commander_profiles.at(900).training = 4;
        country.saved_extension.emplace();
        auto& extra = *country.saved_extension;
        for (int slot = 0; slot < 6; ++slot) put(extra, 32 + slot * 4, -1);
        put(extra, 32, 900);
        for (int slot = 0; slot < 47; ++slot) put(extra,56 + slot * 4,slot == 11 ? -1 : slot + 1);
        extra[245] = std::byte{1};extra[246] = std::byte{1};
        economy.catalog.definitions.construction_avoid[0] = {3};
        economy.battle.tile_overlays.resize(1);
        auto& overlay = economy.battle.tile_overlays[0].raw;
        overlay[5] = std::byte{1};overlay[6] = std::byte{3};overlay[8] = std::byte{5};overlay[9] = std::byte{255};overlay[15] = std::byte{1};
        const auto loaded = economy.load();
        const auto& actual = loaded.countries.at(0);
        require(actual.headquarters_deployments == std::vector<std::int32_t>{900},
                "Saved headquarters deployment list loaded from wrong offsets");
        put(extra, 36, 900);
        rejects(economy, "Invalid saved headquarters deployment list");
        put(extra, 36, -1);
        put(extra, 40, 900);
        rejects(economy, "Invalid saved headquarters deployment list");
        put(extra, 40, -1);
        require(actual.resources == rules::ResourceAmounts{777,888,999} && actual.income_multiplier == 1.25f
                && actual.income_technology == rules::ResourceAmounts{3,2,1},"Saved economic fields loaded from wrong offsets");
        for (int slot = 0; slot < 47; ++slot) require(actual.card_cooldowns[slot] == (slot == 11 ? -1 : slot + 1),"Saved cooldown slot displaced");
        for (int type = 0; type < 22; ++type) require(actual.army_technology[type] == type - 1,"Recruitment technology offset displaced");
        require(actual.transport_technology == 3 && loaded.tiles[0].unit->commander->training == 4,
                "Transport technology or commander training was not loaded");
        require(actual.turn_started && actual.turn_flag78 && loaded.tiles[0].construction->capital_id == 5
                && loaded.tiles[0].construction->used && loaded.tiles[0].construction->facility == 3,"Saved country/building flags lost");
    }
    Synthetic data;
    const auto raw = data.battle.armies[0].raw;
    auto position = data.load();
    require(position.countries.size() == 2 && !position.countries.at(0).ai_controlled && position.countries.at(1).ai_controlled,
            "Same-group countries lost independent control state");
    require(position.tiles[0].country == 0 && position.tiles[1].country == 1 && !position.tiles[2].country,
            "Ownership used relationship groups or assigned neutral tile");
    require(data.unit().strength == 123 && data.unit().maximum_strength == 125 && data.unit().movement == 9,
            "Two truncations, rank-2 bonus or positive movement reset differ");
    require(data.battle.armies[0].raw == raw, "Initialization modified forensic source");
    data.battle.armies[0].raw[19] = std::byte{255};
    data.battle.armies[0].raw[26] = std::byte{255};
    data.battle.armies[0].raw[27] = std::byte{3};
    put(data.battle.countries[0].base,20,1);
    position = data.load();
    require(position.tiles[0].unit->death_event == -1 && position.tiles[0].unit->objective == -1 && position.tiles[0].unit->fort_cooldown == 3
            && position.countries.at(0).survival_mode == 1, "Objective, cooldown or survival mode loaded from wrong field");
    data.battle.armies[0].raw[19] = std::byte{1};
    data.battle.armies[0].raw[26] = std::byte{17};
    require(data.unit().death_event == 17, "Death event loaded from wrong saved field");
    data.battle.armies[0].raw[26] = std::byte{128};
    require(data.unit().death_event == -128, "Death event lost signed byte interpretation");
    data.battle.armies[0].raw[26] = std::byte{255};
    require(data.unit().objective == 1, "Saved target unit was not restored");
    data.battle.armies[0].raw[19] = std::byte{0};
    data.battle.armies[0].raw[27] = std::byte{0};
    data.battle.header.words[11] = 1;
    data.battle.header.words[12] = 22;
    const auto outcome = content::initialize_battle_rules(data.battle,2,8);
    require(outcome.game_mode == 2 && outcome.round == 8 && outcome.round_limit == 22
            && outcome.victory_mode == 1 && !outcome.player_won, "Battle rules loaded from wrong header words");
    data.battle.countries[0].saved_extension.emplace();
    for (int slot = 0; slot < 6; ++slot) put(*data.battle.countries[0].saved_extension, 32 + slot * 4, -1);
    (*data.battle.countries[0].saved_extension)[247] = std::byte{1};
    require(data.load().countries.at(0).capture_warning_issued,"Saved capture warning not restored");
    data.battle.countries[0].saved_extension.reset();
    data.battle.unresolved_44.resize(2);
    for (auto& event : data.battle.unresolved_44) put(event,0,17);
    put(data.battle.unresolved_44[0],20,4);
    data.battle.unresolved_44[0][40] = std::byte{1};
    put(data.battle.unresolved_44[1],8,5);
    put(data.battle.unresolved_44[1],16,123);
    put(data.battle.unresolved_44[1],20,999);
    const std::string first_name = "france";
    for (std::size_t i = 0; i < first_name.size(); ++i) data.battle.unresolved_44[0][24+i] = std::byte(first_name[i]);
    const std::string replacement_name = "gbr";
    for (std::size_t i = 0; i < replacement_name.size(); ++i) data.battle.unresolved_44[1][24+i] = std::byte(replacement_name[i]);
    const auto events = content::initialize_battle_rules(data.battle,1,8).events;
    require(events.size() == 1 && events[0].id == 17 && events[0].effect == 5 && events[0].dialogue_id == 123
            && events[0].target_tile == 4 && events[0].consumed && events[0].country_name[0] == 'g'
            && events[0].country_name[3] == '\0' && events[0].country_name[4] == 'c',
            "Duplicate trigger insertion differs from original");
    data.battle.unresolved_44.clear();
    data.battle.armies[0].raw[23] = std::byte{1};
    require(data.unit().attack_blocked, "Saved attack flag was not loaded");
    data.battle.armies[0].raw[23] = std::byte{2};
    rejects(data, "Invalid saved attack flag");
    data.battle.armies[0].raw[23] = std::byte{0};
    data.battle.armies[0].raw[24] = std::byte{1};
    data.battle.armies[0].raw[20] = std::byte{200};
    data.battle.armies[0].raw[30] = std::byte{255};
    put(data.battle.armies[0].raw,28,-7,2);
    const auto turn_state = data.unit();
    require(turn_state.recovery_requested && turn_state.behavior == 200 && turn_state.pending_behavior == 255
            && turn_state.behavior_round == -7 && turn_state.commander->rank == 2 && turn_state.commander->nobility_rank == 1,
            "Saved recovery, behavior signedness or general ranks lost");
    data.battle.armies[0].raw[24] = std::byte{0};
    data.battle.armies[0].raw[20] = std::byte{0};
    data.battle.armies[0].raw[30] = std::byte{0};
    put(data.battle.armies[0].raw,28,0,2);
    data.battle.armies[0].raw[31] = std::byte{3};
    data.battle.armies[0].raw[22] = std::byte{1};
    data.battle.tile_states.resize(1);
    put(data.battle.tile_states[0].raw,0,1);
    put(data.battle.tile_states[0].raw,4,2);
    position = data.load();
    require(position.tiles[0].unit->fire == 3 && position.tiles[0].unit->transported
            && position.tiles[0].fire == 0 && position.tiles[1].fire == 2,
            "Unit/ground fire or transport persisted fields were conflated");
    data.battle.armies[0].raw[31] = std::byte{255};
    require(data.unit().fire == -1,"Signed stored fire was normalized");
    data.battle.armies[0].raw[31] = std::byte{0};
    data.battle.armies[0].raw[22] = std::byte{0};
    data.battle.tile_states.clear();
    data.catalog.definitions.commander_profiles[900].rank = 3;
    require(data.unit().strength == 118 && data.unit().maximum_strength == 120, "Nonmonotonic rank bonus was normalized");
    data.battle.armies[0].raw[13] = std::byte{0};
    require(data.unit().movement == 0, "Spent movement refilled");
    data.battle.armies[0].raw[13] = std::byte{255};
    require(data.unit().movement == 0, "Negative movement not clamped");
    data.battle.armies[0].raw[13] = std::byte{1};
    data.catalog.definitions.armies[0].category = rules::ArmyCategory::navy;
    require(data.unit().movement == 6, "Naval movement incorrectly uses general movement ability");
    data.catalog.definitions.commanders[900].skills = {18, -1, -1, -1};
    require(data.unit().movement == 7, "Naval skill 18 missing");
    data.catalog.definitions.armies[0].category = rules::ArmyCategory::artillery;
    data.catalog.definitions.commanders[900].skills = {6, -1, -1, -1};
    data.catalog.definitions.commander_profiles[900].items = {50, 51};
    data.catalog.definitions.items[50] = {9, 4, 2};
    data.catalog.definitions.items[51] = {9, 50, 3};
    require(data.unit().movement == 15, "Artillery skill/item movement or target filter differ");
    data.catalog.definitions.commanders[900].skills = {-1, 6, -1, -1};
    require(data.unit().movement == 13, "Skill prefix incorrectly compacted");
    put(data.battle.countries[0].base, 176, 5);
    data.battle.armies[0].raw[14] = std::byte{1};
    require(data.unit().morale == -2, "Country modifier or penalty floor differ");
    data.battle.armies[0].raw[14] = std::byte{254};
    require(data.unit().morale == -3, "Morale floor differs");
    data.catalog.definitions.commanders[900].skills = {22, -1, -1, -1};
    require(data.unit().morale == -2, "Skill 22 did not exempt country modifier");
    data.catalog.definitions.commanders[900].skills = {3, -1, -1, -1};
    require(data.unit().morale == 0, "Skill 3 did not remove negative morale");
    data.catalog.definitions.commanders[900].skills = {-1, -1, -1, -1};
    data.battle.armies[0].raw[15] = std::byte{3};
    require(data.unit().morale == -2, "Duration-gated morale penalty applied");
    // Single forest without a second layer is deliberately vegetation zero.
    data.world.cells[0][0] = std::byte{2};
    data.world.cells[1][0] = std::byte{2}; data.world.cells[1][4] = std::byte{2};
    data.world.cells[2][0] = std::byte{2}; data.world.cells[2][4] = std::byte{2}; data.world.cells[2][5] = std::byte{1};
    data.world.cells[3][0] = std::byte{8}; data.world.cells[3][4] = std::byte{2};
    data.world.cells[4][0] = std::byte{2}; data.world.cells[4][1] = std::byte{1}; data.world.cells[4][4] = std::byte{8};
    position = data.load();
    const std::array<int, 6> vegetation{0, 1, 2, 1, 2, 0};
    const std::array<int, 6> movement{5, 4, 5, 7, 7, 3};
    for (std::size_t id = 0; id < 6; ++id) {
        require(position.tiles[id].vegetation == vegetation[id] && position.tiles[id].movement_cost == movement[id], "Layered terrain mismatch");
    }
    data.catalog.terrain_variant_counts[2][0] = 0;
    require(data.load().tiles[1].vegetation == 1, "Dual zero-count forests lost original plant branch");
    data.world.cells[2][8] = std::byte{17}; data.world.cells[2][9] = std::byte{34};
    data.battle.tile_overlays.resize(1);
    auto& overlay = data.battle.tile_overlays[0].raw;
    put(overlay,0,2,2);
    overlay[4] = std::byte{255}; overlay[9] = std::byte{255};
    overlay[12] = std::byte{1}; overlay[13] = std::byte{8}; overlay[14] = std::byte{32};
    const auto movement_tile = data.load().tiles[2];
    require(movement_tile.river_edges == 17 && movement_tile.sea_blocked_edges == 34
            && movement_tile.bridge_edges == std::array<std::uint8_t,3>{1,8,32}, "World and overlay movement edges were conflated");
    data.battle.armies[0].raw[18] = std::byte{1};
    rejects(data, "HQ commander");
    data.battle.armies[0].raw[18] = std::byte{0};
    put(data.battle.armies[0].raw, 6, 0, 2);
    rejects(data, "Invalid strength");
    put(data.battle.armies[0].raw, 6, 125, 2);
    data.catalog.definitions.commander_profiles[900].rank = 15;
    rejects(data, "rank outside");
    data.catalog.definitions.commander_profiles[900].rank = 2;
    data.world.cells[1][5] = std::byte{99};
    rejects(data, "World tile 1");
    std::cout << "PASS: load rounding, movement, morale, layered terrain, identity and unsupported sources\n";
}

template<class T> T read(std::istream& stream) {
    T value;
    if (!(stream >> value)) throw std::runtime_error("Truncated/malformed position expectations");
    return value;
}
void expect(std::istream& stream, const char* value) { require(read<std::string>(stream) == value, std::string("Expected ") + value); }

void original(char** argv) {
    std::ifstream catalog_stream(argv[1]);
    const auto catalog = content::read_combat_catalog(catalog_stream);
    const auto world = reference::read_world_map(tools::read_file(argv[2]));
    const auto saved = reference::read_saved_battle(tools::read_file(argv[3]));
    const auto position = content::initialize_combat_snapshot(saved.battle, world, catalog);
    std::ifstream expected(argv[4]);
    expect(expected, "EW4-LOADED-POSITION");
    require(read<int>(expected) == 1, "Wrong position expectation version");
    expect(expected, "GRID");
    require(read<int>(expected) == world.width && read<int>(expected) == world.height, "World dimensions differ");
    expect(expected, "COUNTRIES");
    const int country_count = read<int>(expected);
    require(country_count == static_cast<int>(saved.battle.countries.size()), "Country coverage differs");
    std::map<int, int> country_keys;
    std::set<int> saved_keys;
    for (int i = 0; i < country_count; ++i) {
        const int key = read<int>(expected);
        const auto name = read<std::string>(expected);
        const auto army_name = read<std::string>(expected);
        int saved_key = -1;
        for (std::size_t index = 0; index < saved.battle.countries.size(); ++index) {
            if (saved.battle.countries[index].country_name() == name) {
                require(saved_key == -1, "Ambiguous country name in expectations");
                saved_key = static_cast<int>(index);
                require(saved.battle.countries[index].army_country_name() == army_name, "Army country differs");
            }
        }
        require(saved_key >= 0 && saved_keys.insert(saved_key).second && country_keys.emplace(key, saved_key).second, "Country identity mapping failed");
        const auto& country = position.countries.at(saved_key);
        require(country.name == name, "Loaded country name differs from original");
        require(country.relationship_group == read<int>(expected), "Relationship group differs");
        require(country.ai_controlled == read<bool>(expected), "AI control differs");
        require(std::bit_cast<std::uint32_t>(country.defense_bonus) == read<std::uint32_t>(expected), "Country defense differs");
    }
    expect(expected, "TILES");
    const int count = read<int>(expected);
    require(count == position.grid.tile_count(), "Incomplete world coverage");
    int active = 0;
    for (int id = 0; id < count; ++id) {
        require(read<int>(expected) == id, "World expectation order differs");
        const auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        const auto equal = [&](bool value, const char* field) { require(value, std::string(field) + " differs at tile " + std::to_string(id)); };
        equal(tile.active == read<bool>(expected), "Active region");
        active += tile.active ? 1 : 0;
        equal(tile.terrain_id == read<int>(expected), "Terrain ID");
        equal(tile.vegetation == read<int>(expected), "Vegetation");
        equal(tile.movement_cost == read<int>(expected), "Movement cost");
        const int owner = read<int>(expected);
        equal(tile.country.value_or(-1) == (owner < 0 ? -1 : country_keys.at(owner)), "Ownership");
        const int building = read<int>(expected);
        const int level = read<int>(expected);
        equal((tile.construction ? tile.construction->type : -1) == building, "Construction");
        equal((tile.construction ? tile.construction->level : 0) == level, "Construction level");
        equal(tile.installation.has_value() == read<bool>(expected), "Installation");
        const auto penalties = tile.installation ? catalog.definitions.installation_penalties.at(*tile.installation) : rules::DefensePenalties{};
        for (const auto penalty : penalties) equal(penalty == read<int>(expected), "Installation penalty");
        for (int category = 0; category < 5; ++category) {
            for (int ignore = 0; ignore < 2; ++ignore) {
                const auto reduction = rules::tile_defense_reduction(position, catalog.definitions, id, static_cast<rules::ArmyCategory>(category), ignore != 0);
                equal(std::bit_cast<std::uint32_t>(reduction) == read<std::uint32_t>(expected), "Defense reduction bits");
            }
        }
    }
    expect(expected, "UNITS");
    const int units = read<int>(expected);
    int actual_units = 0;
    for (const auto& tile : position.tiles) actual_units += tile.unit ? 1 : 0;
    require(units == actual_units && units > 0, "Unit coverage differs");
    std::set<int> seen;
    for (int i = 0; i < units; ++i) {
        const int id = read<int>(expected);
        require(seen.insert(id).second, "Duplicate observed unit");
        const auto& unit = position.tiles.at(static_cast<std::size_t>(id)).unit.value();
        const auto equal = [&](bool value, const char* field) { require(value, std::string(field) + " differs at unit " + std::to_string(id)); };
        const auto& army = catalog.definitions.armies.at(unit.definition_index);
        const auto owner = position.tiles.at(static_cast<std::size_t>(id)).country.value();
        const auto* profile = catalog.find_army(saved.battle.countries.at(static_cast<std::size_t>(owner)).army_country_name(), army.type, army.grade);
        (void)profile;
        const std::array<int, 17> fields{army.type, static_cast<int>(army.category), army.grade, army.base_strength, army.movement,
            army.minimum_attack, army.maximum_attack, army.weapon, army.minimum_range, army.maximum_range, army.consumption,
            unit.strength, unit.maximum_strength, unit.morale, unit.veteran_level, unit.fort_cooldown, unit.movement};
        for (const auto value : fields) equal(value == read<int>(expected), "Definition/loaded field");
        const int general = read<int>(expected);
        equal((unit.commander ? unit.commander->definition_id : -1) == general, "Commander identity");
        if (general >= 0) {
            const auto& commander = *unit.commander;
            equal(catalog.definitions.commander_profiles.at(general).rank == read<int>(expected), "Commander rank");
            equal(catalog.definitions.commander_profiles.at(general).nobility_rank == read<int>(expected), "Commander nobility");
            equal(commander.active_skill_count == read<int>(expected), "Commander active slots");
            for (const auto value : commander.abilities) equal(value == read<int>(expected), "Commander ability");
            for (const auto value : commander.items) equal(value == read<int>(expected), "Commander equipment");
        }
        const auto input = rules::resolve_damage_unit(position, catalog.definitions, id);
        const std::array<int, 7> queries{input.minimum_attack, input.maximum_attack, rules::damage_roll_count(input),
            input.equipment_attack, input.equipment_defense, input.adjacent_attack, input.adjacent_defense};
        for (const auto value : queries) equal(value == read<int>(expected), "Damage input query");
    }
    expect(expected, "END");
    std::string extra;
    require(!(expected >> extra), "Trailing position observations");
    std::cout << "PASS: original load matched " << count << " world tiles (" << active << " active), " << units
              << " units, " << country_count << " countries and " << count * 10 << " defense queries\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 1 || argc == 5, "Usage: combat-position-test [catalog world save original-observation]");
        embedded();
        if (argc == 5) original(argv);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
