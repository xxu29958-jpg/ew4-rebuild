#include "content/combat_catalog.hpp"
#include "reference/battle_data.hpp"
#include "rules/unit_turn.hpp"
#include "file_bytes.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace ew4::rules;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated/malformed turn observation");
    return value;
}
void expect(std::istream& input, const char* token) {
    require(read<std::string>(input) == token, std::string("Expected ") + token);
}
int section(std::istream& input, const char* token, int exact = 0) {
    expect(input,token);
    const int count = read<int>(input);
    require(count > 0 && count < 100000 && (exact == 0 || count == exact), "Invalid turn observation count");
    return count;
}
void end(std::istream& input) {
    expect(input,"END");
    std::string extra;
    require(!(input >> extra), "Trailing turn observation");
}

std::array<int,17> state(const CombatUnitSnapshot& unit) {
    return {unit.strength, unit.maximum_strength, unit.movement, unit.veteran_level, unit.damage_experience,
            unit.base_morale, unit.morale_duration, unit.morale, unit.morale_situation, unit.fire,
            unit.fort_cooldown, unit.behavior, unit.pending_behavior, unit.behavior_round,
            unit.transported, unit.attack_blocked, unit.recovery_requested};
}
void compare(const CombatUnitSnapshot& actual, const CombatUnitSnapshot& expected, const std::string& label) {
    const auto actual_state = state(actual);
    const auto expected_state = state(expected);
    for (std::size_t index = 0; index < actual_state.size(); ++index) {
        require(actual_state[index] == expected_state[index], label + " field " + std::to_string(index)
                + ": actual=" + std::to_string(actual_state[index]) + " expected=" + std::to_string(expected_state[index]));
    }
    require(actual.definition_index == expected.definition_index && actual.commander.has_value() == expected.commander.has_value(),
            label + " definition/general existence");
    if (actual.commander) {
        const auto& left = *actual.commander;
        const auto& right = *expected.commander;
        require(left.definition_id == right.definition_id && left.rank == right.rank && left.nobility_rank == right.nobility_rank
                && left.abilities == right.abilities && left.items == right.items && left.active_skill_count == right.active_skill_count,
                label + " general state changed");
    }
}

struct Fixture {
    CombatDefinitions definitions;
    CombatSnapshot position{{5,5},std::vector<CombatTileSnapshot>(25),{{0,{0,false,0}},{1,{1,true,0}},{2,{0,true,0}}}};
    BattleRandom random;
    Fixture() {
        definitions.armies.push_back({0,ArmyCategory::infantry,0,1,5,0,1,1,100,6});
        definitions.commanders[900] = {{-1,-1,-1,-1}};
        definitions.items[900] = {5,7,4};
        definitions.construction_supply[0] = {6};
        for (auto& tile : position.tiles) tile.active = true;
        auto& tile = position.tiles[12];
        tile.country = 0;
        tile.unit = CombatUnitSnapshot{0,50,100,0,0,0,{}};
        tile.unit->movement = 6;
        random.restore_state(19);
    }
    CombatUnitSnapshot& unit() { return *position.tiles[12].unit; }
    void general(int profile) {
        if (profile == 0) return;
        unit().commander = CommanderSnapshot{900,{},4,{-1,-1},0,profile == 1 ? 3 : 9};
        if (profile == 2) unit().commander->items = {900,900};
        if (profile == 3) {
            definitions.items[900] = {13,4,4};
            for (const int id : {11,13}) {
                auto& tile = position.tiles[static_cast<std::size_t>(id)];
                tile.country = 0;
                tile.unit = CombatUnitSnapshot{0,50,100,0,0,0,CommanderSnapshot{900,{},4,{900,900}}};
            }
        }
    }
    void finish() { finish_tile_turn(position,definitions,12,random); }
};

void embedded() {
    Fixture healing;
    healing.unit().strength = 95;
    healing.unit().veteran_level = 5;
    healing.unit().fire = 1;
    healing.position.tiles[12].construction = ConstructionSnapshot{0,1};
    healing.finish();
    require(healing.unit().strength == 96 && healing.unit().movement == 0 && healing.unit().attack_blocked,
            "Recovery must clamp before fire damage and spending actions");
    require(healing.random.state() != 19,"Burning turn failed to advance RNG");

    Fixture spent;
    spent.general(2);
    spent.unit().attack_blocked = true;
    spent.unit().veteran_level = 5;
    spent.finish();
    require(spent.unit().strength == 60,"Spent unit recovered resting bonuses or lost nobility recovery");
    spent.unit().strength = 50;
    spent.unit().recovery_requested = true;
    spent.unit().fort_cooldown = 3;
    spent.finish();
    require(spent.unit().strength == 80 && !spent.unit().recovery_requested,"Explicit recovery did not override spent/cooldown state");
    spent.unit().strength = 50;
    spent.unit().recovery_requested = true;
    spent.position.countries.at(0).morale_pressure = -1;
    spent.finish();
    require(spent.unit().strength == 50 && spent.unit().recovery_requested,"Any nonzero country pressure must suppress all healing");

    Fixture adjacent;
    adjacent.general(3);
    adjacent.unit().attack_blocked = true;
    adjacent.position.tiles[11].country = 2; // Different country, same relationship group.
    adjacent.position.tiles[13].country = 1; // Enemy's identical equipment must not contribute.
    adjacent.finish();
    require(adjacent.unit().strength == 68,"Adjacent recovery must follow relationship group and both item slots");
    adjacent.unit().strength = 50;
    adjacent.position.tiles[11].active = false;
    adjacent.finish();
    require(adjacent.unit().strength == 60,"Inactive neighbor supplied recovery");

    Fixture reset;
    reset.general(1);
    reset.unit().commander->rank = 2;
    reset.unit().commander->abilities[6] = 3;
    reset.unit().fort_cooldown = 1;
    reset.unit().morale_duration = 1;
    reset.unit().base_morale = 1;
    reset.unit().behavior = 3;
    reset.unit().pending_behavior = 6;
    reset.unit().behavior_round = 7;
    const auto result = begin_unit_turn(reset.unit(),reset.definitions,reset.position.countries.at(0),7);
    require(reset.unit().strength == 62 && reset.unit().maximum_strength == 125 && reset.unit().movement == 9
            && reset.unit().base_morale == 0 && reset.unit().morale_duration == 0 && reset.unit().behavior == 6
            && reset.unit().behavior_round == 0 && result.cooldown_expired && result.scheduled_behavior_applied,
            "Reset lost proportional truncation, movement, timers or scheduled behavior");
    reset.unit().behavior_round = 6;
    reset.unit().pending_behavior = 2;
    const auto later = begin_unit_turn(reset.unit(),reset.definitions,reset.position.countries.at(0),8);
    require(reset.unit().behavior == 6 && reset.unit().behavior_round == 6 && !later.scheduled_behavior_applied,
            "Overdue behavior was applied without exact original round equality");
    const auto before = reset.unit();
    reset.definitions.armies[0].base_strength = 0;
    reset.unit().commander.reset();
    const auto invalid = reset.unit();
    bool rejected = false;
    try { (void)begin_unit_turn(reset.unit(),reset.definitions,reset.position.countries.at(0),8); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected,"Invalid maximum accepted");
    compare(reset.unit(),invalid,"Failed reset mutated unit");
    reset.unit() = before;
    reset.unit().strength = std::numeric_limits<int>::max();
    restore_unit_strength(reset.unit(),1);
    require(reset.unit().strength == std::numeric_limits<int>::min(),"Original 32-bit recovery overflow was changed");

    Fixture failed;
    failed.general(2);
    failed.definitions.items.clear();
    const auto saved = failed.unit();
    rejected = false;
    try { failed.finish(); } catch (const std::out_of_range&) { rejected = true; }
    require(rejected && failed.random.state() == 19,"Missing content was hidden or RNG consumed on failure");
    compare(failed.unit(),saved,"Failed finish mutated unit");
    std::cout << "PASS: recovery order, spend override, pressure, neighbor eligibility, reset timers and atomic failure\n";
}

void matrix(const char* path) {
    std::ifstream input(path);
    expect(input,"EW4-TURN"); require(read<int>(input) == 2,"Wrong isolated turn version");
    expect(input,"LIB");
    require(read<std::string>(input) == "9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b","Wrong reference SO");
    const auto endings = section(input,"END_TILE",3456);
    for (int index = 0; index < endings; ++index) {
        Fixture fixture;
        fixture.position.countries.at(0).morale_pressure = read<int>(input);
        fixture.unit().attack_blocked = read<bool>(input);
        fixture.unit().recovery_requested = read<bool>(input);
        fixture.unit().fort_cooldown = read<int>(input);
        fixture.unit().veteran_level = read<int>(input);
        const auto supply = read<int>(input);
        if (supply >= 0) {
            fixture.position.tiles[12].construction = ConstructionSnapshot{0,1};
            fixture.definitions.construction_supply[0] = {supply};
        }
        fixture.general(read<int>(input));
        const auto strength = read<int>(input);
        const auto recovery = read<bool>(input);
        const auto movement = read<int>(input);
        const auto blocked = read<bool>(input);
        const auto random = read<std::uint64_t>(input);
        fixture.finish();
        require(fixture.unit().strength == strength && fixture.unit().recovery_requested == recovery
                && fixture.unit().movement == movement && fixture.unit().attack_blocked == blocked && fixture.random.state() == random,
                "Original tile end differs at " + std::to_string(index));
    }
    const auto resets = section(input,"RESET",2880);
    for (int index = 0; index < resets; ++index) {
        Fixture fixture;
        auto& army = fixture.definitions.armies[0];
        army.category = static_cast<ArmyCategory>(read<int>(input));
        army.movement = read<int>(input);
        fixture.unit().maximum_strength = read<int>(input);
        fixture.unit().fort_cooldown = read<int>(input);
        fixture.unit().morale_duration = read<int>(input);
        fixture.unit().behavior_round = read<int>(input);
        fixture.unit().base_morale = 1;
        fixture.unit().behavior = 3;
        fixture.unit().pending_behavior = 6;
        fixture.unit().attack_blocked = true;
        std::array<int,10> expected;
        for (auto& value : expected) value = read<int>(input);
        const auto random = read<std::uint64_t>(input);
        const auto old_cooldown = fixture.unit().fort_cooldown;
        const auto scheduled = fixture.unit().behavior_round;
        const auto result = begin_unit_turn(fixture.unit(),fixture.definitions,fixture.position.countries.at(0),7);
        const auto& unit = fixture.unit();
        const std::array<int,10> actual{unit.strength,unit.maximum_strength,unit.movement,unit.fort_cooldown,unit.base_morale,
                                     unit.morale_duration,unit.morale,unit.behavior,unit.behavior_round,unit.attack_blocked};
        require(actual == expected && fixture.random.state() == random && result.cooldown_expired == (old_cooldown == 1)
                && result.scheduled_behavior_applied == (scheduled == 7),"Original unit reset differs at " + std::to_string(index));
    }
    const auto heals = section(input,"HEAL",25);
    for (int index = 0; index < heals; ++index) {
        Fixture fixture;
        fixture.unit().strength = read<int>(input);
        const auto amount = read<int>(input);
        const auto expected = read<int>(input);
        restore_unit_strength(fixture.unit(),amount);
        require(fixture.unit().strength == expected,"Original direct recovery differs at " + std::to_string(index));
    }
    const auto generals = section(input,"GENERAL_RESET",3000);
    for (int index = 0; index < generals; ++index) {
        Fixture fixture;
        fixture.general(1);
        auto& general = *fixture.unit().commander;
        general.rank = read<int>(input);
        fixture.definitions.armies[0].category = static_cast<ArmyCategory>(read<int>(input));
        fixture.definitions.armies[0].movement = read<int>(input);
        general.active_skill_count = read<int>(input);
        const auto mode = read<int>(input);
        general.abilities[6] = 4;
        fixture.definitions.commanders[900].skills = {6,18,3,22};
        fixture.position.countries.at(0).morale_pressure = 2;
        if (mode != 0) {
            general.items = {900,900};
            fixture.definitions.items[900] = {mode == 3 ? 13 : 9,3,mode == 1 ? -1 : 2};
        }
        std::array<int,4> expected;
        for (auto& value : expected) value = read<int>(input);
        const auto random = read<std::uint64_t>(input);
        (void)begin_unit_turn(fixture.unit(),fixture.definitions,fixture.position.countries.at(0),7);
        const auto& unit = fixture.unit();
        const std::array<int,4> actual{unit.strength,unit.maximum_strength,unit.movement,unit.morale};
        require(actual == expected && fixture.random.state() == random,"Original general reset differs at " + std::to_string(index));
    }
    const auto chains = section(input,"FIRE_CHAIN",2880);
    for (int index = 0; index < chains; ++index) {
        Fixture fixture;
        fixture.general(1);
        fixture.random.restore_state(read<std::uint64_t>(input));
        fixture.unit().fire = read<int>(input);
        auto& tile = fixture.position.tiles[12];
        tile.fire = read<int>(input);
        fixture.unit().strength = read<int>(input);
        fixture.unit().veteran_level = 5;
        const auto type = read<int>(input);
        if (type >= 0) {
            tile.construction = ConstructionSnapshot{type,type == 4 ? 3 : 1};
            fixture.definitions.construction_supply[type] = {6,6,6};
        }
        const auto strength = read<int>(input); const auto unit_fire = read<int>(input);
        const auto ground_fire = read<int>(input); const auto level = read<int>(input);
        const auto random = read<std::uint64_t>(input);
        fixture.finish();
        require(fixture.unit().strength == strength && fixture.unit().fire == unit_fire && tile.fire == ground_fire
                && (tile.construction ? tile.construction->level : 0) == level && fixture.random.state() == random,
                "Original recovery/fire chain differs at " + std::to_string(index));
    }
    end(input);
    std::cout << "PASS: 3456 tile endings, 2880 resets, 25 recoveries, 3000 general resets, 2880 recovery/fire chains\n";
}

struct NaturalReader {
    std::istream& input;
    const ew4::content::CombatCatalog& catalog;
    CombatSnapshot position;
    std::map<std::string,int> countries;

    std::optional<int> country() {
        const auto name = read<std::string>(input);
        if (name == "NONE") return {};
        CombatCountrySnapshot value{read<int>(input),read<bool>(input),0,read<int>(input)};
        const auto next = static_cast<int>(countries.size());
        const auto [found,inserted] = countries.emplace(name,next);
        const auto id = found->second;
        if (inserted) position.countries[id] = value;
        const auto& existing = position.countries.at(id);
        require(existing.relationship_group == value.relationship_group && existing.ai_controlled == value.ai_controlled
                && existing.morale_pressure == value.morale_pressure,"Inconsistent country capture");
        return id;
    }
    std::optional<CombatUnitSnapshot> unit(std::optional<int> expected_country) {
        if (!read<bool>(input)) return {};
        const auto owner = country();
        require(owner && (!expected_country || owner == expected_country),"Unit and tile countries disagree");
        std::string name;
        for (const auto& [key,id] : countries) if (id == *owner) name = key;
        std::array<int,11> definition;
        for (auto& value : definition) value = read<int>(input);
        const auto* profile = catalog.find_army(name,definition[0],definition[2]);
        require(profile != nullptr,"Captured army missing from catalog");
        const auto& army = catalog.definitions.armies.at(profile->definition_index);
        const std::array<int,11> actual{army.type,static_cast<int>(army.category),army.grade,army.base_strength,army.movement,
                                      army.minimum_attack,army.maximum_attack,army.weapon,army.minimum_range,army.maximum_range,profile->consumption};
        require(actual == definition,"Captured army disagrees with catalog");
        CombatUnitSnapshot value{};
        value.definition_index = profile->definition_index;
        value.strength = read<int>(input); value.maximum_strength = read<int>(input); value.movement = read<int>(input);
        value.veteran_level = read<int>(input); value.damage_experience = read<int>(input); value.base_morale = read<int>(input);
        value.morale_duration = read<int>(input); value.morale = read<int>(input); value.morale_situation = read<int>(input);
        value.fire = read<int>(input); value.fort_cooldown = read<int>(input); value.behavior = read<int>(input);
        value.pending_behavior = read<int>(input); value.behavior_round = read<int>(input);
        value.transported = read<bool>(input); value.attack_blocked = read<bool>(input); value.recovery_requested = read<bool>(input);
        if (read<bool>(input)) {
            CommanderSnapshot commander{};
            commander.definition_id = read<int>(input);
            commander.rank = read<int>(input); commander.nobility_rank = read<int>(input);
            for (auto& ability : commander.abilities) ability = read<int>(input);
            commander.active_skill_count = read<int>(input);
            for (auto& item : commander.items) item = read<int>(input);
            for (const auto skill : catalog.definitions.commanders.at(commander.definition_id).skills) {
                require(skill == read<int>(input),"Captured general definition differs");
            }
            value.commander = commander;
        }
        return value;
    }
    std::pair<int,CombatTileSnapshot> tile() {
        const auto id = read<int>(input);
        if (id == -1) return {-1,{}};
        position.grid.require_tile(id);
        const auto x = read<int>(input); const auto y = read<int>(input);
        require(id == y * position.grid.width + x,"Captured tile coordinates disagree with world");
        CombatTileSnapshot value;
        value.active = read<bool>(input); value.terrain_id = read<int>(input);
        value.vegetation = read<int>(input); value.fire = read<int>(input);
        const auto type = read<int>(input); const auto level = read<int>(input); const auto supply = read<int>(input);
        int actual_supply = 0;
        if (type >= 0) {
            value.construction = ConstructionSnapshot{type,level};
            const auto& levels = catalog.definitions.construction_supply.at(type);
            if (level > 0 && static_cast<std::size_t>(level) <= levels.size()) actual_supply = levels[static_cast<std::size_t>(level - 1)];
        }
        require(actual_supply == supply,"Original construction supply differs from catalog");
        value.country = country();
        value.unit = unit(value.country);
        return {id,value};
    }
};

void natural(const char* path, const char* catalog_path, const char* world_path) {
    std::ifstream input(path), catalog_input(catalog_path);
    const auto catalog = ew4::content::read_combat_catalog(catalog_input);
    const auto world = ew4::reference::read_world_map(ew4::tools::read_file(world_path));
    expect(input,"EW4-TURN-NATURAL"); require(read<int>(input) == 1,"Wrong natural turn version");
    expect(input,"TRACE"); require(read<std::string>(input).size() == 64,"Missing observation hash");
    const auto endings = section(input,"END_TILE");
    for (int index = 0; index < endings; ++index) {
        const auto call = read<int>(input); (void)read<int>(input); // Round is unchanged by tile-end.
        BattleRandom random;
        random.restore_state(read<std::uint64_t>(input));
        const auto expected_rng = read<std::uint64_t>(input);
        NaturalReader reader{input,catalog,{{world.width,world.height},std::vector<CombatTileSnapshot>(world.cells.size()),{}},{}};
        const auto [id,before] = reader.tile();
        require(id >= 0,"Missing source tile");
        reader.position.tiles.at(static_cast<std::size_t>(id)) = before;
        for (const auto neighbor : reader.position.grid.neighbors(id)) {
            const auto [captured,tile] = reader.tile();
            require(captured == neighbor,"Missing or reordered original neighbor");
            if (captured >= 0) reader.position.tiles.at(static_cast<std::size_t>(captured)) = tile;
        }
        const auto [after_id,expected] = reader.tile();
        require(after_id == id,"Tile identity changed");
        finish_tile_turn(reader.position,catalog.definitions,id,random);
        const auto& actual = reader.position.tiles.at(static_cast<std::size_t>(id));
        const auto label = "Natural tile end call " + std::to_string(call);
        require(actual.fire == expected.fire && actual.unit.has_value() == expected.unit.has_value()
                && actual.construction.has_value() == expected.construction.has_value() && random.state() == expected_rng,
                label + " fire/existence/RNG");
        if (actual.construction) require(actual.construction->type == expected.construction->type && actual.construction->level == expected.construction->level,
                                         label + " construction");
        if (actual.unit) compare(*actual.unit,*expected.unit,label);
    }
    for (const auto* mode : {"RESET","HEAL"}) {
        const auto count = section(input,mode);
        for (int index = 0; index < count; ++index) {
            const auto call = read<int>(input); const auto round = read<int>(input);
            const auto random_before = read<std::uint64_t>(input); const auto random_after = read<std::uint64_t>(input);
            const bool reset = std::string(mode) == "RESET";
            const auto amount = reset ? 0 : read<int>(input);
            NaturalReader reader{input,catalog,{{1,1},{},{}},{}};
            auto before = reader.unit({}); const auto expected = reader.unit({});
            require(before && expected && reader.position.countries.size() == 1,"Missing unit/country");
            if (reset) (void)begin_unit_turn(*before,catalog.definitions,reader.position.countries.begin()->second,round);
            else restore_unit_strength(*before,amount);
            compare(*before,*expected,std::string("Natural ") + mode + " call " + std::to_string(call));
            require(random_before == random_after,"Original pure unit operation consumed RNG");
        }
        std::cout << "PASS: " << count << " natural " << mode << " calls\n";
    }
    end(input);
    std::cout << "PASS: " << endings << " natural complete tile-end calls\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) embedded();
        else if (argc == 2) matrix(argv[1]);
        else if (argc == 4) natural(argv[1],argv[2],argv[3]);
        else throw std::invalid_argument("Expected no arguments, matrix, or natural/catalog/world");
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
