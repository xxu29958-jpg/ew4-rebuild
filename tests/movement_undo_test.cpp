#include "rules/movement_action.hpp"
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
    if (!(input >> value)) throw std::runtime_error("Truncated arrival observation");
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
    result.terrain_movement[0] = 3;
    result.commanders[42] = {{-1,-1,-1,-1}};
    return result;
}
void original(std::istream& input) {
    expect(input,"EW4-UNDO");
    require(read<int>(input) == 1,"Wrong undo version");
    expect(input,"CASES");
    require(read<int>(input) == 12,"Missing full movement observations");
    const auto defs = definitions();
    int available_count = 0, applied_count = 0;
    int captures = 0;
    int events = 0;
    int defeats = 0;
    int random_changes = 0;
    int diplomacy_changes = 0;
    int warning_changes = 0;
    for (int index = 0; index < 12; ++index) {
        try {
            expect(input,"CASE");
            require(read<int>(input) == index,"Case order differs");
            BattleRulesContext battle;
            battle.game_mode = read<int>(input);
            battle.victory_mode = read<int>(input);
            battle.round = 2;
            battle.round_limit = 12;
            const int effect = read<int>(input);
            const bool consumed = boolean(input);
            const auto seed = read<std::uint64_t>(input);
            const int event_center = read<int>(input);
            const bool commander = boolean(input);
            const int destination = read<int>(input);
            const bool invalidated = boolean(input);
            if (effect >= 0) {
                TriggerEventSnapshot event;
                event.id = 17;
                event.effect = effect;
                event.target_tile = event_center;
                event.consumed = consumed;
                battle.events.push_back(event);
            }
            BattleRandom random;
            PlatformRandom random_platform;
            random.restore_state(seed);
            CombatSnapshot position{{3,3},{},{}};
            position.tiles.resize(9);
            for (int id = 0; id < 3; ++id) {
                expect(input,"COUNTRY");
                auto& country = position.countries[id];
                country.relationship_group = read<int>(input);
                country.ai_controlled = boolean(input);
                country.survival_mode = read<int>(input);
                country.capture_warning_issued = boolean(input);
                country.local_player = id == 0;
            }
            for (int id = 0; id < 9; ++id) {
                expect(input,"TILE");
                auto& tile = position.tiles[static_cast<std::size_t>(id)];
                const int owner = read<int>(input);
                const int structure = read<int>(input);
                const bool occupied = boolean(input);
                tile.terrain_id = read<int>(input);
                tile.fire = read<int>(input);
                tile.objective = read<int>(input);
                tile.capture_event = read<int>(input);
                tile.active = true;
                tile.movement_cost = 3;
                if (owner >= 0) {
                    tile.country = owner;
                    position.countries.at(owner).territory_order.push_back(id);
                }
                if (structure >= 0) tile.construction = ConstructionSnapshot{structure,4};
                if (occupied) {
                    tile.unit = CombatUnitSnapshot{0,100,100,0,0,0,{}};
                    tile.unit->movement = 12;
                    tile.unit->attack_blocked = true;
                    if (id == 0 && commander) tile.unit->commander = CommanderSnapshot{42,{},0,{-1,-1}};
                }
            }
            const int old_group = position.countries.at(1).relationship_group;
            const bool old_warning = position.countries.at(1).capture_warning_issued;
            const auto result = execute_movement(position,defs,0,0,destination,battle,random, random_platform,false);
            require(result.status == MovementStatus::applied,"Movement did not apply");
            require(result.path.front()==0 && result.path.back()==destination,"Movement endpoints differ");
            captures += !result.territory_changes.empty();
            events += static_cast<int>(result.consumed_events.size());
            defeats += !result.removed_units.empty();
            random_changes += random.state() != seed;
            diplomacy_changes += position.countries.at(1).relationship_group != old_group;
            warning_changes += position.countries.at(1).capture_warning_issued != old_warning;
            expect(input,"UNDO");
            const bool available=boolean(input), applied=boolean(input), remains=boolean(input);
            auto opportunity = result.undo;
            if (invalidated) opportunity.reset();
            require(available==opportunity.has_value(),"Undo availability differs");
            available_count += available;
            const auto moved_position=position;
            const auto moved_battle=battle;
            const auto moved_random=random.state();
            if (opportunity) {
                auto rejected=position;
                require(!undo_movement(rejected,defs,1,*opportunity) && rejected==position,
                        "Wrong-country undo changed state");
                require(undo_movement(position,defs,0,*opportunity)==applied,"Original undo outcome differs");
                const auto returned=position;
                require(!undo_movement(position,defs,0,*opportunity) && position==returned,
                        "Repeated undo changed state");
            } else require(!applied,"Unavailable original undo applied");
            applied_count += applied;
            require(!remains,"Original opportunity was not consumed");
            require(battle==moved_battle && random.state()==moved_random,"Undo rewound non-position state");
            expect(input,"RESULT");
            const bool ended = boolean(input);
            const bool won = boolean(input);
            const auto final_random = read<std::uint64_t>(input);
            const bool event_consumed = boolean(input);
            require(battle.player_won.has_value() == ended && battle.player_won.value_or(false) == won,
                    "Battle result differs");
            require(random.state() == final_random,"Random consumption differs");
            require((battle.events.empty() ? consumed : battle.events[0].consumed) == event_consumed,
                    "Event consumption differs");
            for (int id = 0; id < 3; ++id) {
                expect(input,"COUNTRY-AFTER");
                const auto& country = position.countries.at(id);
                require(country.relationship_group == read<int>(input),"Relationship change differs");
                require(country.capture_warning_issued == boolean(input),"Capture warning differs");
                const int count = read<int>(input);
                require(count == static_cast<int>(country.territory_order.size()),"Territory size differs");
                for (int tile : country.territory_order) require(tile == read<int>(input),"Territory order differs");
            }
            for (int id = 0; id < 9; ++id) {
                expect(input,"TILE-AFTER");
                const auto& tile = position.tiles[static_cast<std::size_t>(id)];
                require(tile.country.value_or(-1) == read<int>(input),"Tile owner differs");
                require(tile.fire == read<int>(input),"Ground fire differs");
                require(tile.capture_event == read<int>(input),"Capture trigger differs");
                require(tile.unit.has_value() == boolean(input),"Unit placement differs");
                if (tile.unit) {
                    const auto& unit = *tile.unit;
                    const std::array values{unit.strength,unit.movement,unit.base_morale,unit.morale_duration,
                                            unit.morale,unit.morale_situation};
                    for (const int value : values) require(value == read<int>(input),"Unit state differs at tile " + std::to_string(id));
                }
            }
        } catch (const std::exception& error) {
            throw std::runtime_error("Arrival case " + std::to_string(index) + ": " + error.what());
        }
    }
    expect(input,"END");
    input >> std::ws;
    require(input.eof(),"Unexpected trailing observation");
    require(available_count>=6 && applied_count==available_count,"Missing positive undo cases");
    std::cout << "12 original undo scenarios matched: " << available_count << " available, "
              << applied_count << " applied; owners/order/unit/morale/RNG and rejection checks passed\n";
}
} // namespace
int main(int argc,char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("Usage: movement-undo-test original-observations");
        std::ifstream input(argv[1]);
        require(input.good(),"Cannot open arrival observations");
        original(input);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
