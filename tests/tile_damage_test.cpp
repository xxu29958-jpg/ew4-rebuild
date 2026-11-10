#include "rules/tile_damage.hpp"
#include <algorithm>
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
    if (!(input >> value)) throw std::runtime_error("Truncated death observation");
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
CombatDefinitions definitions() {
    CombatDefinitions result;
    result.armies.push_back({0,ArmyCategory::infantry,0,1,5,0,1,1,100,6});
    result.commanders[42] = {{-1,-1,-1,-1}};
    result.commanders[0] = {{-1,-1,-1,-1}};
    return result;
}
void original(std::istream& input) {
    expect(input,"EW4-TILE-DAMAGE");
    require(read<int>(input) == 1,"Wrong death version");
    expect(input,"CASES");
    require(read<int>(input) == 576,"Incomplete death matrix");
    const auto defs = definitions();
    int deaths = 0, events = 0, transfers = 0, victories = 0, death_quotes = 0, kill_quotes = 0;
    for (int index = 0; index < 576; ++index) {
        try {
            expect(input,"CASE");
            require(read<int>(input) == index,"Case order differs");
            BattleRulesContext battle;
            battle.game_mode = read<int>(input);
            battle.round = 2;
            battle.round_limit = 12;
            const int damage = read<int>(input);
            const int general_kind = read<int>(input);
            const int event_kind = read<int>(input);
            TriggerEventSnapshot event;
            event.id = 17;
            event.effect = read<int>(input);
            event.target_tile = 4;
            event.consumed = event_kind == 3;
            TileDamageInput request{1,damage,{}};
            request.instant = boolean(input);
            const int active = read<int>(input);
            if (active >= 0) request.active_country = active;
            const int killer = read<int>(input);
            if (killer >= 0) request.killer_country = killer;
            request.killer_commander = read<int>(input);
            const std::array<std::string,3> names{"C0","C2","missing"};
            const auto& name = names.at(static_cast<std::size_t>(read<int>(input)));
            std::copy(name.begin(),name.end(),event.country_name.begin());
            battle.events.push_back(event);
            const auto seed = read<std::uint64_t>(input);
            BattleRandom random;
            random.restore_state(seed);
            PlatformRandom platform(read<std::uint32_t>(input));
            CombatSnapshot position{{3,3},{},{}};
            position.tiles.resize(9);
            for (int id = 0; id < 3; ++id) {
                expect(input,"COUNTRY");
                auto& country = position.countries[id];
                country.relationship_group = read<int>(input);
                country.ai_controlled = boolean(input);
                country.survival_mode = read<int>(input);
                country.local_player = id == 0;
                country.name = "C" + std::to_string(id);
            }
            for (int id = 0; id < 9; ++id) {
                expect(input,"TILE");
                auto& tile = position.tiles[static_cast<std::size_t>(id)];
                const int owner = read<int>(input);
                const int structure = read<int>(input);
                const bool occupied = boolean(input);
                tile.terrain_id = read<int>(input);
                tile.objective = read<int>(input);
                const int objective = read<int>(input);
                tile.active = true;
                tile.country = owner;
                position.countries.at(owner).territory_order.push_back(id);
                if (structure >= 0) tile.construction = ConstructionSnapshot{structure,4};
                if (occupied) {
                    tile.unit = CombatUnitSnapshot{0,100,100,0,0,0,{}};
                    tile.unit->movement = 6;
                    tile.unit->objective = objective;
                    if (id == 1 && general_kind != 0) {
                        tile.unit->commander = CommanderSnapshot{general_kind == 1 ? 42 : 0,{},0,{-1,-1}};
                        tile.unit->death_event = event_kind == 0 ? -1 : event_kind == 2 ? 19 : 17;
                    }
                }
            }
            const auto result = apply_tile_damage(position,defs,request,battle,random,platform);
            require(result.status == TileDamageStatus::applied,"Damage rejected");
            expect(input,"RESULT");
            require(result.died == boolean(input),"Death result differs");
            const bool ended = boolean(input);
            const bool won = boolean(input);
            require(battle.player_won.has_value() == ended && battle.player_won.value_or(false) == won,
                    "Battle outcome differs");
            require(random.state() == read<std::uint64_t>(input),"Battle random consumption differs");
            require(battle.events[0].consumed == boolean(input),"Event consumption differs");
            require(platform.next() == read<int>(input),"Platform random consumption differs");
            require(result.deferred_visual_removal == boolean(input),"Immediate/deferred removal differs");
            deaths += result.died;
            events += static_cast<int>(result.consumed_events.size());
            transfers += position.countries.at(1).territory_order.empty();
            victories += ended;
            for (const auto& quote : result.quotes) {
                death_quotes += quote.kind == CommanderQuoteKind::death;
                kill_quotes += quote.kind == CommanderQuoteKind::kill;
                require(quote.variant >= 1 && quote.variant <= 6,"Invalid quote variant");
            }
            for (int id = 0; id < 3; ++id) {
                expect(input,"COUNTRY-AFTER");
                const auto& country = position.countries.at(id);
                const int count = read<int>(input);
                require(count == static_cast<int>(country.territory_order.size()),"Territory size differs");
                for (int tile : country.territory_order) require(tile == read<int>(input),"Territory order differs");
            }
            for (int id = 0; id < 9; ++id) {
                expect(input,"TILE-AFTER");
                const auto& tile = position.tiles[static_cast<std::size_t>(id)];
                require(tile.country.value_or(-1) == read<int>(input),"Owner differs");
                require(tile.fire == read<int>(input),"Ground fire differs");
                require(tile.unit.has_value() == boolean(input),"Unit removal differs");
                if (tile.unit) {
                    const auto& unit = *tile.unit;
                    const std::array values{unit.strength,unit.movement,unit.base_morale,unit.morale_duration,
                                            unit.morale,unit.morale_situation};
                    for (const int value : values) require(value == read<int>(input),"Unit state differs at tile " + std::to_string(id));
                }
            }
        } catch (const std::exception& error) {
            throw std::runtime_error("Death case " + std::to_string(index) + ": " + error.what());
        }
    }
    expect(input,"END");
    input >> std::ws;
    require(input.eof(),"Unexpected trailing observation");
    std::cout << "576 original damage calls matched: " << deaths << " deaths, " << events << " events, "
              << transfers << " defeats, " << victories << " outcomes, " << death_quotes << " death quotes, "
              << kill_quotes << " kill quotes\n";
    require(deaths > 0 && events > 0 && transfers > 0 && victories > 0 && death_quotes > 0 && kill_quotes > 0,
            "Missing positive death branches");
}
void embedded() {
    auto defs = definitions();
    CombatSnapshot position{{3,1},{},{}};
    position.tiles.resize(3);
    position.countries[0] = {1,false,0};
    position.countries[1] = {2,true,0};
    position.countries[0].territory_order = {0};
    position.countries[1].territory_order = {1,2};
    for (int id = 0; id < 3; ++id) {
        auto& tile = position.tiles[static_cast<std::size_t>(id)];
        tile.active = true;
        tile.country = id == 0 ? 0 : 1;
        tile.unit = CombatUnitSnapshot{0,100,100,0,0,0,{}};
    }
    BattleRulesContext battle;
    battle.game_mode = 1;
    BattleRandom random;
    PlatformRandom platform(0);
    const auto before = platform.state();
    const auto battle_before = random.state();
    const TileDamageInput request{1,100,0,42,0,false};
    position.tiles[1].unit->commander = CommanderSnapshot{42,{},0,{-1,-1},0,0,true};
    auto result = apply_tile_damage(position,defs,request,battle,random,platform);
    require(result.status == TileDamageStatus::headquarters_lifecycle_required
            && position.tiles[1].unit->strength == 100 && platform.state() == before && random.state() == battle_before,
            "HQ death partially committed");
    position.tiles[1].unit->commander->headquarters_owned = false;
    position.tiles[2].unit->commander = CommanderSnapshot{42,{},0,{-1,-1},0,0,true};
    position.countries[1].survival_mode = 0;
    result = apply_tile_damage(position,defs,request,battle,random,platform);
    require(result.status == TileDamageStatus::headquarters_lifecycle_required && position.tiles[1].unit->strength == 100
            && position.tiles[2].unit && platform.state() == before && random.state() == battle_before,
            "HQ defeat failed to roll back quote/random or units");
    position.tiles[2].unit->commander.reset();
    position.countries[1].survival_mode = 2;
    position.tiles[1].unit->death_event = 17;
    TriggerEventSnapshot event;
    event.id = 17;
    event.country_name.fill('X');
    battle.events.push_back(event);
    bool rejected = false;
    try { (void)apply_tile_damage(position,defs,request,battle,random,platform); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && position.tiles[1].unit->strength == 100 && !battle.events[0].consumed
            && platform.state() == before && random.state() == battle_before,"Malformed event partially committed");
    battle.events.clear();
    position.tiles[1].unit.reset();
    result = apply_tile_damage(position,defs,request,battle,random,platform);
    require(result.status == TileDamageStatus::no_unit && random.state() == battle_before && platform.state() == before,
            "Empty damage changed random state");
    std::cout << "Death rollback and empty-target checks passed\n";
}
}
int main(int argc,char** argv) {
    try {
        embedded();
        if (argc == 2) {
            std::ifstream input(argv[1]);
            require(input.good(),"Cannot open death observations");
            original(input);
        } else if (argc != 1) throw std::invalid_argument("Usage: tile-damage-test [observations]");
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
