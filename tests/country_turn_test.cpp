#include "support/country_turn_observation.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement_action.hpp"
#include "content/combat_position.hpp"
#include "file_bytes.hpp"

#include <bit>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;
using namespace ew4::test::country_turn_observation;
void original(const char* path) {
    std::ifstream input(path);expect(input,"EW4-COUNTRY-TURN");equal(read<int>(input),1,"Format");
    expect(input,"CASES");equal(read<int>(input),144,"Case count");
    const auto defs = definitions();
    for (int index = 0; index < 144; ++index) {
        try {
            expect(input,"CASE");equal(read<int>(input),index,"Case sequence");const int round = read<int>(input);
            auto before = state(input);BattleRandom random(static_cast<std::int32_t>(before.random));
            expect(input,"QUERY");const auto income = country_income(before.position,defs,0);
            equal(income.money,read<int>(input),"Money income");equal(income.industry,read<int>(input),"Industry income");
            equal(income.food,read<int>(input),"Food income");equal(country_food_consumption(before.position,defs,0),read<int>(input),"Consumption");
            const auto started = begin_country_turn(before.position,defs,0,round);
            (void)started;expect(input,"START");compare(before.position,random.state(),state(input));
            finish_country_turn(before.position,defs,0,random);expect(input,"FINISH");compare(before.position,random.state(),state(input));
        } catch (const std::exception& error) { throw std::runtime_error("Case " + std::to_string(index) + ": " + error.what()); }
    }
    expect(input,"END");std::string trailing;require(!(input >> trailing),"Trailing country turn data");
    std::cout << "144 original country starts and finishes matched, including ordered claims and RNG\n";
}
void natural(char** argv) {
    std::ifstream catalog_input(argv[2]);
    const auto catalog = content::read_combat_catalog(catalog_input);
    const auto world = reference::read_world_map(tools::read_file(argv[3]));
    const auto saved = reference::read_saved_battle(tools::read_file(argv[4]));
    auto position = content::initialize_combat_snapshot(saved.battle,world,catalog);
    auto battle = content::initialize_battle_rules(saved.battle,static_cast<int>(saved.header.game_mode),static_cast<int>(saved.header.game_round));
    BattleRandom random;
    ew4::rules::PlatformRandom random_platform;
    for (const auto& [source,target] : {std::pair{2786,2943},std::pair{2953,2955}}) {
        require(execute_movement(position,catalog.definitions,0,source,target,battle,random, random_platform).status == MovementStatus::applied,
                "Natural initial movements failed");
    }
    std::ifstream input(argv[1]);expect(input,"EW4-NATURAL-ECONOMY");equal(read<int>(input),1,"Natural format");
    expect(input,"COUNTRIES");equal(read<int>(input),5,"Natural country count");
    for (int id = 0; id < 5; ++id) {
        expect(input,"COUNTRY");equal(read<int>(input),id,"Natural country ID");
        const auto& country = position.countries.at(id);
        equal(country.resources.money,read<int>(input),"Loaded money");equal(country.resources.industry,read<int>(input),"Loaded industry");
        equal(country.resources.food,read<int>(input),"Loaded food");
        equal(std::bit_cast<std::uint32_t>(country.income_multiplier),read<std::uint32_t>(input),"Loaded income multiplier");
        equal(country.income_technology.money,read<int>(input),"Loaded money technology");
        equal(country.income_technology.industry,read<int>(input),"Loaded industry technology");
        equal(country.income_technology.food,read<int>(input),"Loaded food technology");
        equal(country.morale_pressure,read<int>(input),"Loaded shortage");
        equal(static_cast<int>(country.turn_started),read<int>(input),"Loaded turn flag");
        equal(static_cast<int>(country.turn_flag78),read<int>(input),"Loaded flag78");
        for (int cooldown : country.card_cooldowns) equal(cooldown,read<int>(input),"Loaded card cooldown");
        const auto income = country_income(position,catalog.definitions,id);
        equal(income.money,read<int>(input),"Natural money income");equal(income.industry,read<int>(input),"Natural industry income");
        equal(income.food,read<int>(input),"Natural food income");
        equal(country_food_consumption(position,catalog.definitions,id),read<int>(input),"Natural consumption");
    }
    expect(input,"TILES");equal(read<int>(input),441,"Natural active tiles");
    for (const auto& tile : position.tiles) {
        if (!tile.active) continue;
        expect(input,"TILE");equal(read<std::size_t>(input),static_cast<std::size_t>(&tile - position.tiles.data()),"Natural tile ID");
        const auto income = tile_income(tile,catalog.definitions);
        equal(income.money,read<int>(input),"Natural tile money");equal(income.industry,read<int>(input),"Natural tile industry");
        equal(income.food,read<int>(input),"Natural tile food");
        equal(tile.construction ? tile.construction->type : -1,read<int>(input),"Natural building type");
        equal(tile.construction ? tile.construction->level : 0,read<int>(input),"Natural building level");
        equal(tile.construction ? tile.construction->capital_id : -1,read<int>(input),"Natural capital");
        equal(tile.construction ? static_cast<int>(tile.construction->used) : 0,read<int>(input),"Natural building used");
        const int consumption = tile.unit ? (commander_has_skill(catalog.definitions,*tile.unit,22) ? 0
            : catalog.definitions.armies.at(tile.unit->definition_index).consumption) : -1;
        equal(consumption,read<int>(input),"Natural unit consumption");
        const float multiplier = tile.unit ? commander_income_multiplier(*tile.unit,catalog.definitions) : 1.0f;
        equal(multiplier,read<float>(input),"Natural commander multiplier");
    }
    expect(input,"CONSTRUCTIONS");const int rows = read<int>(input);
    std::size_t loaded_rows = 0;
    for (const auto& [type,levels] : catalog.definitions.construction_income) { (void)type; loaded_rows += levels.size(); }
    equal(loaded_rows,static_cast<std::size_t>(rows),"Building income row count");
    for (int n = 0; n < rows; ++n) {
        const int type = read<int>(input), level = read<int>(input);
        const auto& income = catalog.definitions.construction_income.at(type).at(level - 1);
        equal(income.money,read<int>(input),"Catalog tax");equal(income.industry,read<int>(input),"Catalog industry");
        equal(income.food,read<int>(input),"Catalog food");equal(catalog.definitions.construction_supply.at(type).at(level - 1),read<int>(input),"Catalog supply");
    }
    expect(input,"CAPITALS");equal(read<int>(input),12,"Capital count");
    for (int n = 0; n < 12; ++n) { const int id = read<int>(input); equal(catalog.definitions.capital_tax.at(id),read<int>(input),"Capital tax"); }
    expect(input,"END");std::string trailing;require(!(input >> trailing),"Trailing natural economy observation");
    std::cout << "Same save and movements: five country economies, 441 tiles, 20 building rows and 12 capitals matched\n";
}
void embedded() {
    auto defs = definitions();
    CombatSnapshot position{{3,1},std::vector<CombatTileSnapshot>(3),{{0,{0,false,0}}}};
    for (int id = 0; id < 3; ++id) { position.tiles[id].active = true; change_territory_owner(position,id,0); }
    position.tiles[0].construction = ConstructionSnapshot{0,1,-1,true};
    position.tiles[1].construction = ConstructionSnapshot{0,1,-1,true};
    auto& country = position.countries.at(0);country.resources = {9998,0,10};country.income_multiplier = 0.75f;
    country.income_technology = {1,2,3};country.card_cooldowns[0] = -1;country.card_cooldowns[1] = 2;
    position.tiles[0].unit = CombatUnitSnapshot{0,20,100,0,0,0,{}};
    position.tiles[0].unit->commander = CommanderSnapshot{9000,{},1,{-1,-1}};
    position.tiles[0].unit->movement = 0;position.tiles[0].unit->attack_blocked = true;
    auto income = country_income(position,defs,0);
    require(income == ResourceAmounts{23,20,30},"Per-tile truncation and country technology order");
    auto first = position;const auto start = begin_country_turn(first,defs,0,1);
    require(first.countries.at(0).resources == country.resources && start.income == ResourceAmounts{},"First round charged income/food");
    require(first.tiles[0].unit->movement == 6 && !first.tiles[0].construction->used,"First round skipped refresh");
    const auto second = begin_country_turn(position,defs,0,2);
    require(second.food_consumed == 10 && position.countries.at(0).resources == ResourceAmounts{9999,20,30},"Credit cap then food consumption");
    BattleRandom random(19);finish_country_turn(position,defs,0,random);
    require(!position.countries.at(0).turn_started && position.countries.at(0).card_cooldowns[0] == -1
        && position.countries.at(0).card_cooldowns[1] == 1,"End flags/cooldown signed boundary");
    const auto before = position;const auto seed = random.state();
    auto bad = defs;bad.construction_supply.erase(0);bool rejected = false;
    try { finish_country_turn(position,bad,0,random); } catch (const std::exception&) { rejected = true; }
    require(rejected,"Missing construction supply accepted");compare(position,random.state(),{before,seed});
    bad = defs;bad.armies.clear();rejected = false;
    try { (void)begin_country_turn(position,bad,0,2); } catch (const std::exception&) { rejected = true; }
    require(rejected,"Missing army definition accepted");compare(position,random.state(),{before,seed});
    std::cout << "Country income, first-round behavior and failed command atomicity passed\n";
}
}
int main(int argc, char** argv) {
    try {
        if (argc == 1) embedded();
        else if (argc == 2) original(argv[1]);
        else if (argc == 5) natural(argv);
        else throw std::runtime_error("Expected no arguments or country matrix");
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
