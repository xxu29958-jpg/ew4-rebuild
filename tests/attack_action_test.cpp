#include "rules/attack_action.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
void require(bool condition,const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated attack observation");
    return value;
}
void expect(std::istream& input,const std::string& token) {
    require(read<std::string>(input) == token,"Expected " + token);
}
bool boolean(std::istream& input) {
    const int value = read<int>(input);
    require(value == 0 || value == 1,"Invalid boolean");
    return value != 0;
}
template<class T> void equal(T actual,T expected,const std::string& name) {
    require(actual == expected,name + ": got " + std::to_string(actual) + ", expected " + std::to_string(expected));
}
CombatDefinitions definitions() {
    CombatDefinitions result;
    result.commanders[42] = {{-1,-1,-1,-1}};
    result.terrain_type_by_id = {{0,0},{1,0}};
    result.terrain_penalties[0] = {0,0,0};
    result.installation_penalties[0] = {0,0,0};
    for (int type = 0; type < 4; ++type) result.construction_avoid[type] = {0,0,0};
    return result;
}
void embedded() {
    auto defs = definitions();
    defs.armies.push_back({0,ArmyCategory::infantry,0,40,40,3,1,1,100,6});
    CombatSnapshot position{{3,1},{},{}};
    position.countries[0] = {1,false,0};
    position.countries[1] = {2,true,0};
    position.countries[0].territory_order = {0};
    position.countries[1].territory_order = {1,2};
    position.tiles.resize(3);
    for (int id = 0; id < 3; ++id) {
        auto& tile = position.tiles[static_cast<std::size_t>(id)];
        tile.active = true;
        tile.country = id == 0 ? 0 : 1;
        tile.unit = CombatUnitSnapshot{0,id == 0 ? 100 : 1,100,0,0,0,{}};
        tile.unit->movement = 6;
    }
    BattleRulesContext battle;
    battle.game_mode = 1;
    HeadquartersState headquarters{12,149};
    BattleRandom random;
    random.restore_state(100);
    PlatformRandom platform(0);
    const auto initial_platform = platform.state();
    const auto unchanged = [&]() {
        require(position.tiles[0].unit->strength == 100 && position.tiles[1].unit->strength == 1
                && position.tiles[2].unit->strength == 1 && position.tiles[0].fire == 0
                && position.tiles[1].fire == 0 && position.tiles[0].unit->movement == 6
                && !position.tiles[0].unit->attack_blocked && !position.countries.at(0).last_command_instant
                && position.countries.at(0).kills_by_type[0] == 0 && !battle.player_won
                && battle.collected_medals == 0 && headquarters.medals == 12 && headquarters.refresh_progress == 149
                && random.state() == 100 && platform.state() == initial_platform,"Rejected attack partially committed");
    };
    auto result = execute_attack(position,defs,{1,0,1,true},battle,headquarters,random,platform);
    require(result.status == AttackStatus::wrong_country,"Wrong country accepted");
    unchanged();
    result = execute_attack(position,defs,{0,0,2,true},battle,headquarters,random,platform);
    require(result.status == AttackStatus::illegal_target,"Out-of-range attack accepted");
    unchanged();
    position.tiles[1].unit->commander = CommanderSnapshot{42,{},0,{-1,-1},0,0,true};
    result = execute_attack(position,defs,{0,0,1,true},battle,headquarters,random,platform);
    require(result.status == AttackStatus::headquarters_commander_required,"HQ participant accepted");
    unchanged();
    position.tiles[1].unit->commander.reset();
    position.tiles[2].unit->commander = CommanderSnapshot{42,{},0,{-1,-1},0,0,true};
    position.countries.at(1).survival_mode = 0;
    result = execute_attack(position,defs,{0,0,1,true},battle,headquarters,random,platform);
    require(result.status == AttackStatus::headquarters_commander_required,"HQ country defeat accepted");
    unchanged();
    // The refusal above occurs after damage preparation, fire and attacker XP;
    // all state owners and both random streams must still be unchanged.
    position.tiles[2].unit->commander.reset();
    position.countries.at(1).survival_mode = 2;
    defs.terrain_type_by_id.clear();
    bool threw = false;
    try { (void)execute_attack(position,defs,{0,0,1,true},battle,headquarters,random,platform); }
    catch (const std::invalid_argument&) { threw = true; }
    require(threw,"Missing damage definition accepted");
    unchanged();
    std::cout << "Attack command rejection and post-preparation rollback passed\n";
}
void original(std::istream& input) {
    expect(input,"EW4-ATTACK");
    equal(read<int>(input),1,"Observation version");
    expect(input,"CASES");
    equal(read<int>(input),512,"Full attack case count");
    int deaths = 0, sides = 0, upgrades = 0, refreshes = 0, medals = 0, diplomacy = 0, retained_actions = 0;
    for (int index = 0; index < 512; ++index) {
        try {
            expect(input,"CASE");
            equal(read<int>(input),index,"Case order");
            BattleRulesContext battle;
            battle.game_mode = read<int>(input);
            battle.round = 2;
            battle.round_limit = 12;
            battle.victory_mode = 1;
            battle.collected_medals = 7;
            AttackCommand command{0,read<int>(input),read<int>(input),boolean(input)};
            BattleRandom random;
            random.restore_state(read<std::uint64_t>(input));
            PlatformRandom platform(read<std::uint32_t>(input));
            HeadquartersState headquarters{1000,read<int>(input)};
            auto defs = definitions();
            CombatSnapshot position{{3,3},{},{}};
            position.tiles.resize(9);
            for (int id = 0; id < 3; ++id) {
                expect(input,"COUNTRY");
                auto& country = position.countries[id];
                country.relationship_group = read<int>(input);
                country.ai_controlled = boolean(input);
                country.last_command_instant = boolean(input);
                country.capture_warning_issued = boolean(input);
                country.name = "C" + std::to_string(id);
                country.local_player = id == 0;
            }
            for (int id = 0; id < 9; ++id) {
                expect(input,"TILE");
                auto& tile = position.tiles[static_cast<std::size_t>(id)];
                tile.active = true;
                const int owner = read<int>(input);
                tile.country = owner;
                position.countries.at(owner).territory_order.push_back(id);
                const int building = read<int>(input);
                if (building >= 0) tile.construction = ConstructionSnapshot{building,3};
                if (boolean(input)) tile.installation = 0;
                tile.terrain_id = read<int>(input);
                tile.fire = read<int>(input);
                if (boolean(input)) {
                    ArmyDefinition army{};
                    army.type = read<int>(input);
                    army.category = static_cast<ArmyCategory>(read<int>(input));
                    army.grade = read<int>(input);
                    army.weapon = read<int>(input);
                    army.minimum_attack = 2;
                    army.maximum_attack = 16;
                    army.minimum_range = 1;
                    army.maximum_range = 2;
                    army.base_strength = 100;
                    army.movement = 6;
                    CombatUnitSnapshot unit{defs.armies.size(),read<int>(input),100,0,read<int>(input),0,{}};
                    unit.damage_experience = read<int>(input);
                    const int general = read<int>(input);
                    if (general >= 0) unit.commander = CommanderSnapshot{general,{},0,{-1,-1}};
                    unit.fort_cooldown = read<int>(input);
                    unit.movement = 6;
                    unit.attack_available_cached = true;
                    unit.transported = tile.terrain_id == 1 && army.category != ArmyCategory::navy;
                    defs.armies.push_back(army);
                    tile.unit = unit;
                }
            }
            const int old_group = position.countries.at(1).relationship_group;
            const auto result = execute_attack(position,defs,command,battle,headquarters,random,platform);
            require(result.status == AttackStatus::applied,"Attack rejected");
            expect(input,"RESULT");
            equal(result.main_damage.damage_to_defender,read<int>(input),"Main damage");
            equal(result.main_damage.damage_to_attacker,read<int>(input),"Counter damage");
            equal(result.side_tile.value_or(-1),read<int>(input),"Side tile");
            equal(result.side_damage,read<int>(input),"Side damage");
            equal(random.state(),read<std::uint64_t>(input),"Battle random consumption");
            equal(platform.next(),read<std::int32_t>(input),"Platform random consumption");
            equal(headquarters.medals,read<int>(input),"HQ medals");
            equal(headquarters.refresh_progress,read<int>(input),"HQ refresh progress");
            equal(battle.collected_medals,read<int>(input),"Battle collected medals");
            const bool ended = boolean(input);
            const bool won = boolean(input);
            require(battle.player_won.has_value() == ended && battle.player_won.value_or(false) == won,"Outcome differs");
            for (int id = 0; id < 3; ++id) {
                expect(input,"COUNTRY-AFTER");
                const auto& country = position.countries.at(id);
                equal(country.relationship_group,read<int>(input),"Relationship");
                equal(country.capture_warning_issued,boolean(input),"Warning flag");
                equal(static_cast<int>(country.territory_order.size()),read<int>(input),"Territory count");
                for (int tile : country.territory_order) equal(tile,read<int>(input),"Territory order");
                for (int kills : country.kills_by_type) equal(kills,read<int>(input),"Army kill counter");
            }
            for (int id = 0; id < 9; ++id) {
                expect(input,"TILE-AFTER");
                const auto& tile = position.tiles[static_cast<std::size_t>(id)];
                equal(tile.country.value_or(-1),read<int>(input),"Tile owner");
                equal(tile.fire,read<int>(input),"Ground fire");
                equal(tile.installation.has_value(),boolean(input),"Installation exists");
                equal(tile.unit.has_value(),boolean(input),"Unit exists");
                if (tile.unit) {
                    const auto& unit = *tile.unit;
                    const std::array values{unit.strength,unit.maximum_strength,unit.movement,unit.veteran_level,
                        unit.damage_experience,unit.base_morale,unit.morale_duration,unit.morale,unit.morale_situation,
                        unit.fire,static_cast<int>(unit.attack_blocked),static_cast<int>(unit.attack_available_cached),
                        static_cast<int>(unit.facing_positive)};
                    for (std::size_t field = 0; field < values.size(); ++field) {
                        equal(values[field],read<int>(input),"Tile " + std::to_string(id) + " unit field " + std::to_string(field));
                    }
                }
            }
            for (const auto& step : result.damage_steps) deaths += step.result.died;
            sides += result.side_damage > 0;
            upgrades += static_cast<int>(result.upgrades.size());
            for (const auto& award : result.awards) {
                refreshes += award.kind == AttackAwardKind::refresh;
                medals += award.kind == AttackAwardKind::medal;
            }
            diplomacy += old_group != position.countries.at(1).relationship_group;
            const auto& attacker = position.tiles.at(static_cast<std::size_t>(command.source)).unit;
            retained_actions += attacker && !attacker->attack_blocked;
        } catch (const std::exception& error) {
            throw std::runtime_error("Attack case " + std::to_string(index) + ": " + error.what());
        }
    }
    expect(input,"END");
    input >> std::ws;
    require(input.eof(),"Unexpected trailing observation");
    require(deaths > 0 && sides > 0 && upgrades > 0 && refreshes > 0 && medals > 0 && diplomacy > 0
            && retained_actions > 0,"Missing positive full attack branches");
    std::cout << "512 original attacks matched: " << deaths << " deaths, " << sides << " side hits, "
              << upgrades << " upgrades, " << refreshes << " refresh awards, " << medals << " medals, "
              << diplomacy << " diplomatic changes, " << retained_actions << " retained actions\n";
}
}
int main(int argc,char** argv) {
    try {
        embedded();
        if (argc == 2) {
            std::ifstream input(argv[1]);
            require(input.good(),"Cannot open original attack observations");
            original(input);
        } else if (argc != 1) throw std::invalid_argument("Usage: attack-action-test [observations]");
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
