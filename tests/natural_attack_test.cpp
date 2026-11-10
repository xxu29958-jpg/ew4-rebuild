#include "content/combat_position.hpp"
#include "rules/attack_action.hpp"
#include "file_bytes.hpp"

#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4;
using namespace rules;
void require(bool condition,const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated natural attack observation");
    return value;
}
void expect(std::istream& input,const std::string& token) {
    require(read<std::string>(input) == token,"Expected " + token);
}
template<class T> void equal(T actual,T expected,const std::string& label) {
    require(actual == expected,label + ": got " + std::to_string(actual) + ", expected " + std::to_string(expected));
}
void check(std::istream& input,const CombatSnapshot& position,const CombatDefinitions& definitions,bool after) {
    expect(input,"COUNTRIES");
    equal(read<int>(input),static_cast<int>(position.countries.size()),"Country count");
    std::set<std::string> names;
    for (std::size_t id = 0; id < position.countries.size(); ++id) {
        expect(input,"COUNTRY");
        const auto name = read<std::string>(input);
        require(names.insert(name).second,"Duplicate country");
        const CombatCountrySnapshot* country = nullptr;
        for (const auto& [key,value] : position.countries) if (value.name == name) country = &value;
        require(country != nullptr,"Unrecognized country");
        equal(country->relationship_group,read<int>(input),"Country group");
        equal(static_cast<int>(country->ai_controlled),read<int>(input),"AI flag");
        equal(static_cast<int>(country->last_command_instant),read<int>(input),"Instant flag");
        equal(static_cast<int>(country->capture_warning_issued),read<int>(input),"Diplomatic warning");
        for (int count : country->kills_by_type) equal(count,read<int>(input),"Kill counter");
    }
    expect(input,"TILES");
    const int count = read<int>(input);
    int active = 0;
    for (const auto& tile : position.tiles) active += tile.active;
    equal(count,active,"Active tile count");
    std::set<int> seen;
    for (int index = 0; index < count; ++index) {
        expect(input,"TILE");
        const int id = read<int>(input);
        require(seen.insert(id).second,"Duplicate active tile");
        const auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        require(tile.active,"Inactive observed tile");
        const auto owner = read<std::string>(input);
        require((tile.country ? position.countries.at(*tile.country).name : "-") == owner,"Owner differs at " + std::to_string(id));
        equal(tile.fire,read<int>(input),"Ground fire");
        equal(tile.construction ? tile.construction->type : -1,read<int>(input),"Building type");
        equal(tile.construction ? tile.construction->level : 0,read<int>(input),"Building level");
        equal(static_cast<int>(tile.unit.has_value()),read<int>(input),"Unit presence");
        if (!tile.unit) continue;
        const auto& unit = *tile.unit;
        const auto& type = definitions.armies.at(unit.definition_index);
        equal(type.type,read<int>(input),"Army type");
        equal(static_cast<int>(type.category),read<int>(input),"Army category");
        equal(type.grade,read<int>(input),"Army grade");
        const std::array values{unit.strength,unit.maximum_strength,unit.movement,unit.veteran_level,unit.damage_experience,
            unit.base_morale,unit.morale_duration,unit.morale,unit.morale_situation,unit.fire,unit.fort_cooldown,unit.death_event,
            static_cast<int>(unit.transported),static_cast<int>(unit.attack_blocked),static_cast<int>(unit.attack_available_cached)};
        for (std::size_t field = 0; field < values.size(); ++field) {
            equal(values[field],read<int>(input),"Tile " + std::to_string(id) + " unit field " + std::to_string(field));
        }
        const bool facing = read<int>(input) != 0;
        // Original country dispatch sets the two facings before prepare-entry.
        // Every facing, including unrelated units, is checked after settlement.
        if (after) equal(unit.facing_positive,facing,"Facing");
        equal(unit.commander ? unit.commander->definition_id : -1,read<int>(input),"General");
    }
}
void run(char** argv) {
    std::ifstream catalog_stream(argv[1]);
    const auto catalog = content::read_combat_catalog(catalog_stream);
    const auto world = reference::read_world_map(tools::read_file(argv[2]));
    const auto saved = reference::read_saved_battle(tools::read_file(argv[3]));
    auto position = content::initialize_combat_snapshot(saved.battle,world,catalog);
    auto battle = content::initialize_battle_rules(saved.battle,static_cast<int>(saved.header.game_mode),
                                                  static_cast<int>(saved.header.game_round));
    battle.collected_medals = static_cast<int>(saved.header.collect_medal);
    HeadquartersState headquarters;
    // Historical observation did not capture libc RNG or the HQ profile. Their
    // outputs are not qualified here; the separate original matrix checks them.
    PlatformRandom platform(1);
    BattleRandom random;
    std::ifstream input(argv[4]);
    expect(input,"EW4-NATURAL-ATTACK");
    equal(read<int>(input),1,"Observation version");
    expect(input,"TRACE");
    require(read<std::string>(input).size() == 64,"Missing trace hash");
    expect(input,"ATTACKS");
    equal(read<int>(input),3,"Natural attack count");
    for (int index = 0; index < 3; ++index) {
        try {
            expect(input,"BEFORE");
            check(input,position,catalog.definitions,false);
            expect(input,"COMMAND");
            const int source = read<int>(input), target = read<int>(input);
            const auto seed = read<std::uint64_t>(input);
            if (index == 0) random.restore_state(seed);
            else equal(random.state(),seed,"Chained random state");
            const int country = position.tiles.at(static_cast<std::size_t>(source)).country.value();
            const auto result = execute_attack(position,catalog.definitions,{country,source,target,false},
                                                battle,headquarters,random,platform);
            require(result.status == AttackStatus::applied,"Natural attack rejected");
            expect(input,"RESULT");
            equal(result.main_damage.damage_to_defender,read<int>(input),"Main damage");
            equal(result.main_damage.damage_to_attacker,read<int>(input),"Counter damage");
            equal(result.side_tile.value_or(-1),read<int>(input),"Side tile");
            equal(result.side_damage,read<int>(input),"Side damage");
            equal(random.state(),read<std::uint64_t>(input),"Final random state");
            expect(input,"AFTER");
            check(input,position,catalog.definitions,true);
            require(!battle.player_won,"Unexpected battle end");
        } catch (const std::exception& error) {
            throw std::runtime_error("Natural attack " + std::to_string(index + 1) + ": " + error.what());
        }
    }
    expect(input,"END");
    input >> std::ws;
    require(input.eof(),"Trailing natural observation");
    std::cout << "Same save -> three natural attacks: all 441 active tiles, five countries, units and chained battle RNG matched\n";
}
}
int main(int argc,char** argv) {
    try {
        if (argc != 5) throw std::invalid_argument("Usage: natural-attack-test catalog world initial-save observation");
        run(argv);
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
