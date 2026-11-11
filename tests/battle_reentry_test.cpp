#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/unit_progression.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/new_game.hpp"
#include <array>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    check(bool(input >> value), "Truncated reference observation");
    return value;
}
void token(std::istream& input, const std::string& expected) {
    check(read<std::string>(input) == expected, "Reference framing mismatch");
}
std::string text(const fs::path& path) {
    std::ifstream input(path);
    check(input.good(), "Missing input file");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
rules::CombatDefinitions definitions() {
    rules::CombatDefinitions result;
    result.armies.push_back({15, rules::ArmyCategory::navy, 0, 1, 5, 0, 1, 1, 180, 4});
    result.commanders[2401] = {{-1,-1,-1,-1}};
    result.commander_profiles[2401] = {5, 0, 0, {}, {-1,-1}};
    return result;
}
void entry() {
    auto defs = definitions();
    runtime::GameState game;
    game.position.grid = {4,1};
    game.position.tiles.resize(4);
    game.position.countries[0] = {1,false,0};
    game.position.countries[0].territory_order = {0,1,2,3};
    for (int i = 0; i < 4; ++i) {
        auto& tile = game.position.tiles[i];
        tile.active = true;
        tile.country = 0;
        tile.unit = rules::CombatUnitSnapshot{0,182,216,0,0,0,
            rules::make_scenario_commander(defs,2401)};
        tile.unit->movement = 1;
        tile.unit->morale_situation = 2;
        tile.unit->morale = -2;
        tile.unit->attack_available_cached = true;
    }
    game.position.tiles[1].unit->strength = 1;
    game.position.tiles[1].unit->movement = 0;
    game.position.tiles[2].unit->commander->headquarters_owned = true;
    game.position.tiles[2].unit->commander->abilities[0] = 4;
    auto& removed = *game.position.tiles[3].unit;
    removed.commander.reset(); // A donor consumed outside the suspended battle.
    removed.strength = 63;
    removed.maximum_strength = 185;
    game.battle_random.restore_state(1234);
    game.platform_random = rules::PlatformRandom(56);
    auto expected = game;
    // Values taken from original unit loading, including two integer floors.
    for (int i : {0,2}) {
        expected.position.tiles[i].unit->strength = 181;
        expected.position.tiles[i].unit->movement = 4;
    }
    expected.position.tiles[1].unit->strength = 0;
    expected.position.tiles[3].unit->strength = 61;
    expected.position.tiles[3].unit->maximum_strength = 180;
    expected.position.tiles[3].unit->movement = 4;
    for (auto& tile : expected.position.tiles) {
        tile.unit->morale_situation = 0;
        tile.unit->morale = 0;
    }
    runtime::restore_battle_entry_units(game, defs);
    check(game == expected, "Entry changed unrelated state, lost HQ edits, or converted units incorrectly");
    expected.position.tiles[0].unit->strength = 180;
    expected.position.tiles[2].unit->strength = 180;
    runtime::restore_battle_entry_units(game, defs);
    check(game == expected, "A second explicit disk entry must repeat the original rounding");
    auto invalid = game;
    invalid.position.tiles.back().unit->definition_index = defs.armies.size();
    const auto before = invalid;
    bool failed = false;
    try { runtime::restore_battle_entry_units(invalid, defs); }
    catch (const std::exception&) { failed = true; }
    check(failed && invalid == before, "Failed entry partially changed authoritative state");
}
void progression(const fs::path& path) {
    std::ifstream input(path);
    token(input,"EW4-ZERO-PROGRESSION");
    check(read<int>(input) == 1, "Progression reference version");
    auto defs = definitions();
    defs.armies[0].category = rules::ArmyCategory::infantry;
    for (int i = 0; i < 8; ++i) {
        rules::CombatUnitSnapshot unit{0,read<int>(input),100,0,0,0,{}};
        const int action = read<int>(input);
        const int strength = read<int>(input), level = read<int>(input), experience = read<int>(input);
        const bool death = read<int>(input) != 0;
        bool actual_death = false;
        if (action < 2) actual_death = rules::apply_strength_damage(unit,action);
        else if (action == 2) rules::award_damage_experience(unit,defs,100);
        else { check(action == 3,"Unexpected progression action"); rules::promote_veteran(unit); }
        check(unit.strength == strength && unit.veteran_level == level &&
              unit.damage_experience == experience && actual_death == death,
              "Zero-strength progression differs from original");
    }
    token(input,"END");
    std::string extra;
    check(!(input >> extra),"Trailing progression reference");
}
void turns(const fs::path& path) {
    std::ifstream input(path);
    token(input,"EW4-ZERO-TURN");
    check(read<int>(input) == 1,"Turn reference version");
    for (int i = 0; i < 32; ++i) {
        auto defs = definitions();
        defs.armies[0].category = rules::ArmyCategory::infantry;
        defs.armies[0].base_strength = 100;
        rules::CombatSnapshot position{{5,5},std::vector<rules::CombatTileSnapshot>(25),{{0,{0,false,0}}}};
        for (auto& tile : position.tiles) tile.active = true;
        position.countries[0].morale_pressure = read<int>(input);
        const bool spent = read<int>(input) != 0;
        const int veteran = read<int>(input), supply = read<int>(input), commander = read<int>(input);
        auto& tile = position.tiles[12];
        tile.country = 0;
        tile.unit = rules::CombatUnitSnapshot{0,0,100,0,veteran,0,{}};
        auto& unit = *tile.unit;
        unit.movement = 6;
        unit.attack_blocked = spent;
        if (supply >= 0) {
            tile.construction = rules::ConstructionSnapshot{0,1,-1,false,0};
            defs.construction_supply[0] = {supply};
        }
        if (commander) unit.commander = rules::CommanderSnapshot{2401,{},0,{-1,-1},0,3};
        std::array<int,13> expected;
        for (auto& value : expected) value = read<int>(input);
        const auto random_after = read<std::uint64_t>(input);
        rules::BattleRandom random;
        random.restore_state(19);
        rules::finish_tile_turn(position,defs,12,random);
        const auto& actual = *position.tiles[12].unit;
        const std::array<int,13> fields{actual.strength,actual.maximum_strength,actual.movement,
            actual.veteran_level,actual.damage_experience,actual.base_morale,actual.morale_duration,
            actual.morale,actual.morale_situation,actual.fire,actual.fort_cooldown,
            actual.attack_blocked,actual.recovery_requested};
        check(fields == expected && random.state() == random_after,"Zero-strength turn differs from original");
    }
    token(input,"END");
    std::string extra;
    check(!(input >> extra),"Trailing turn reference");
}
void persistence_check(const fs::path& assets, const fs::path& initial, const fs::path& output) {
    std::istringstream input(text(assets/"combat-catalog.txt"));
    const auto catalog = content::read_combat_catalog(input);
    const auto pack = text(assets/"content-id.txt"), profile = text(assets/"profile-content-id.txt");
    auto career = persistence::decode_career_save(tools::read_file(initial),pack,profile,catalog.definitions).state;
    check(career.battle.has_value(),"Expected active career");
    int target = -1;
    for (int i = 0; i < static_cast<int>(career.battle->position.tiles.size()); ++i) {
        auto& unit = career.battle->position.tiles[i].unit;
        if (unit && unit->commander && !unit->commander->headquarters_owned &&
            unit->maximum_strength > catalog.definitions.armies.at(unit->definition_index).base_strength) {
            target = i;
            unit->strength = 1;
            unit->movement = 1;
            break;
        }
    }
    check(target >= 0 && !fs::exists(output),"Boundary unit missing or output already exists");
    fs::create_directories(output);
    const auto generation = persistence::save_career(output,career,catalog.definitions,0);
    auto candidate = career;
    runtime::restore_battle_entry_units(*candidate.battle,catalog.definitions);
    check(candidate.battle->position.tiles[target].unit->strength == 0,"Expected observed 1HP-to-0HP boundary");
    fs::create_directory(output/"slot.pending");
    bool failed = false;
    try { persistence::save_career(output,candidate,catalog.definitions,generation); }
    catch (const persistence::SaveError&) { failed = true; }
    check(failed && persistence::load_career(output,pack,profile,catalog.definitions).saved->state == career,
          "Failed entry published partial state");
    fs::remove(output/"slot.pending");
    auto retried = persistence::load_career(output,pack,profile,catalog.definitions).saved->state;
    runtime::restore_battle_entry_units(*retried.battle,catalog.definitions);
    check(retried == candidate,"Retry applied the entry conversion twice");
    persistence::save_career(output,retried,catalog.definitions,generation);
    const auto loaded = persistence::load_career(output,pack,profile,catalog.definitions).saved->state;
    check(loaded == candidate,"Pure decode reinitialized units or lost zero-strength state");
    auto invalid = loaded;
    invalid.battle->position.tiles[target].unit->strength = -1;
    failed = false;
    try { persistence::validate_career_state(invalid,catalog.definitions); }
    catch (const persistence::SaveError&) { failed = true; }
    check(failed,"Negative strength accepted");
}
int main(int argc, char** argv) {
    try {
        entry();
        if (argc == 6) {
            const fs::path evidence = argv[1];
            progression(evidence/"zero-progression.txt");
            turns(evidence/"zero-turn-v2.txt");
            persistence_check(argv[2],argv[3],argv[4]);
            check(std::string(argv[5]) == "--qualify","Unknown qualification mode");
        } else check(argc == 1,"Expected evidence assets career new-output --qualify");
        std::cout << "PASS battle entry, state isolation and requested original boundary comparisons\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
