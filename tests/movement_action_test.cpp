#include "rules/movement_action.hpp"
#include "rules/battle_outcome.hpp"
#include "content/combat_position.hpp"
#include "file_bytes.hpp"

#include <bit>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated movement action fixture");
    return value;
}
void expect(std::istream& input, const std::string& value) {
    require(read<std::string>(input) == value, "Expected " + value);
}
int count(std::istream& input, const char* label, int maximum) {
    expect(input, label);
    const int value = read<int>(input);
    require(value >= 0 && value <= maximum, "Invalid count");
    return value;
}
std::optional<int> owner(int value) {
    require(value >= -1, "Invalid country");
    if (value == -1) return {};
    return value;
}

CombatDefinitions definitions() {
    CombatDefinitions defs;
    defs.armies.push_back({0,ArmyCategory::infantry,0,1,5,0,1,1,100,6});
    defs.terrain_movement[0] = 3;
    defs.commanders[900] = {{-1,-1,-1,-1}};
    return defs;
}
CombatSnapshot line() {
    CombatSnapshot state{{4,1},{},{}};
    state.countries[0] = {1,false,0};
    state.countries[1] = {2,true,0};
    state.tiles.resize(4);
    for (int id = 0; id < 4; ++id) {
        auto& tile = state.tiles[static_cast<std::size_t>(id)];
        tile.active = true;
        tile.country = id == 0 ? 0 : 1;
        tile.movement_cost = 3;
        state.countries.at(*tile.country).territory_order.push_back(id);
    }
    state.tiles[0].unit = CombatUnitSnapshot{0,100,100,0,0,0,{}};
    state.tiles[0].unit->movement = 6;
    return state;
}
void unchanged(const CombatSnapshot& state) {
    require(state.tiles[0].unit && state.tiles[0].unit->movement == 6 && !state.tiles[2].unit,
            "Rejected action changed unit");
    require(state.countries.at(0).territory_order == std::vector<int>{0}
            && state.countries.at(1).territory_order == std::vector<int>({1,2,3}),
            "Rejected action changed territory order");
    for (std::size_t id = 0; id < state.tiles.size(); ++id) {
        require(state.tiles[id].country == (id == 0 ? 0 : 1), "Rejected action changed tile owner");
    }
}
void embedded() {
    // Original 0x4d860 on both row parities, both initial facings, all six
    // neighbors: east/southeast/northeast face positive. Instant movement
    // bypasses that animation-state writer and retains the saved direction.
    for (int row : {1, 2}) for (int direction = 0; direction < 6; ++direction)
        for (bool initial : {false, true}) for (bool instant : {false, true}) {
            CombatSnapshot position{{5,5}, std::vector<CombatTileSnapshot>(25), {}};
            position.countries[0] = {1,false,0};
            for (int id = 0; id < 25; ++id) {
                position.tiles[id].active = true;
                position.tiles[id].country = 0;
                position.tiles[id].movement_cost = 1;
                position.countries[0].territory_order.push_back(id);
            }
            const int source = row * 5 + 2;
            const int target = position.grid.neighbors(source)[direction];
            position.tiles[source].unit = CombatUnitSnapshot{0,100,100,0,0,0,{}};
            position.tiles[source].unit->movement = 6;
            position.tiles[source].unit->facing_positive = initial;
                position.tiles[source].objective = 1;
                position.tiles[source].unit->objective = 1;
            BattleRulesContext battle{1,1,22,1,{}};
            BattleRandom random;
            PlatformRandom platform;
            const auto moved = execute_movement(position, definitions(), 0, source, target,
                                                battle, random, platform, instant);
            require(moved.status == MovementStatus::applied, "Facing fixture movement rejected");
                const auto origin_markers = battle_objective_markers(position.tiles[source]);
                const auto destination_markers = battle_objective_markers(position.tiles[target]);
                require(origin_markers.area && !origin_markers.unit && !destination_markers.area && destination_markers.unit,
                        "Ground objective must stay at origin and army objective must follow movement");
            const bool expected = instant ? initial : direction == 0 || direction == 1 || direction == 5;
            require(position.tiles[target].unit->facing_positive == expected,
                    "Animated/instant movement facing differs");
        }
    auto execute_movement = [](CombatSnapshot& position, const CombatDefinitions& definitions,
                               int country, int source, int destination) {
        BattleRulesContext battle{1,1,22,1,{}};
        BattleRandom random;
        PlatformRandom random_platform;
        return ew4::rules::execute_movement(position,definitions,country,source,destination,battle,random, random_platform);
    };
    const auto defs = definitions();
    auto state = line();
    const auto result = execute_movement(state, defs, 0, 0, 2);
    require(result.status == MovementStatus::applied && result.path == std::vector<int>({0,1,2}), "Route not executed");
    require(result.territory_changes == std::vector<TerritoryChange>({{1,1,0},{2,1,0}}), "Claim order differs");
    require(!state.tiles[0].unit && state.tiles[2].unit && state.tiles[2].unit->movement == 0
            && !state.tiles[2].unit->attack_blocked && state.tiles[2].unit->strength == 100, "Move spent attack or HP");
    require(state.countries.at(0).territory_order == std::vector<int>({0,1,2})
            && state.countries.at(1).territory_order == std::vector<int>{3}, "Territory lists not updated");
    require(execute_movement(state, defs, 0, 2, 3).status == MovementStatus::exhausted, "Repeated move accepted");
    state = line();
    require(execute_movement(state, defs, 0, 0, 1).status == MovementStatus::applied
            && state.tiles[1].unit && state.tiles[1].country == 0, "Foreign arrival not committed");
    state = line();
    state.tiles[2].objective = 1;
    require(execute_movement(state, defs, 0, 0, 2).status == MovementStatus::applied
            && state.tiles[2].country == 0, "Destination objective not captured on arrival");
    state = line();
    state.tiles[0].unit->commander = CommanderSnapshot{900,{},0,{-1,-1}};
    state.tiles[0].unit->commander->headquarters_owned = true;
    state.tiles[1].construction = ConstructionSnapshot{4,1};
    require(execute_movement(state, defs, 0, 0, 2).status == MovementStatus::commander_capture_required,
            "Commander reward silently discarded");
    unchanged(state);
    state = line();
    require(execute_movement(state, defs, 1, 0, 2).status == MovementStatus::wrong_country, "Wrong country authorized");
    require(execute_movement(state, defs, 0, 0, 3).status == MovementStatus::unreachable, "Forged reachability accepted");
    state.tiles[0].unit->morale = -3;
    require(execute_movement(state, defs, 0, 0, 2).status == MovementStatus::panic, "Panic ignored");
    state = line();
    state.tiles[1].unit = state.tiles[0].unit;
    require(execute_movement(state, defs, 0, 0, 1).status == MovementStatus::occupied, "Occupied destination accepted");
    require(execute_movement(state, defs, 0, 0, 2).status == MovementStatus::unreachable, "Enemy traversed");
    state = line();
    state.tiles[1].objective = 1;
    auto expanded = execute_movement(state, defs, 0, 0, 2);
    require(expanded.status == MovementStatus::applied && state.tiles[1].country == 1
            && expanded.territory_changes == std::vector<TerritoryChange>{{2,1,0}}, "Intermediate objective annexed");
    state = line();
    state.tiles[1].construction = ConstructionSnapshot{0,1};
    expanded = execute_movement(state, defs, 0, 0, 2);
    require(expanded.status == MovementStatus::applied && state.tiles[1].country == 1, "Intermediate city annexed");
    state = line();
    state.countries[1].relationship_group = 1;
    state.tiles[1].unit = state.tiles[0].unit;
    expanded = execute_movement(state, defs, 0, 0, 2);
    require(expanded.status == MovementStatus::applied && state.tiles[1].unit && state.tiles[1].country == 1
            && state.tiles[1].unit->movement == 6, "Allied occupant replaced or annexed");
    auto naval_defs = defs;
    naval_defs.armies[0].category = ArmyCategory::navy;
    auto sea_state = line();
    sea_state.countries[0].territory_order = {0,1,2,3};
    sea_state.countries[1].territory_order.clear();
    for (auto& tile : sea_state.tiles) { tile.country = 0; tile.terrain_id = 1; }
    sea_state.tiles[0].unit->attack_blocked = true;
    sea_state.tiles[0].unit->fire = 2;
    sea_state.tiles[0].unit->damage_experience = 35;
    auto moved_sea = sea_state;
    const auto naval = execute_movement(moved_sea, naval_defs, 0, 0, 2);
    require(naval.status == MovementStatus::applied && naval.territory_changes == std::vector<TerritoryChange>{{0,0,{}}}
            && !moved_sea.tiles[0].country && moved_sea.countries.at(0).territory_order == std::vector<int>({1,2,3}),
            "Departed empty sea not released");
    require(moved_sea.tiles[2].unit->attack_blocked && moved_sea.tiles[2].unit->fire == 2
            && moved_sea.tiles[2].unit->damage_experience == 35, "Movement reset unrelated unit facts");
    sea_state.tiles[0].construction = ConstructionSnapshot{3,1};
    require(execute_movement(sea_state, naval_defs, 0, 0, 2).status == MovementStatus::applied
            && sea_state.tiles[0].country == 0, "Sea building territory released");
    state = line();
    state.countries[0].territory_order.push_back(1);
    try { (void)execute_movement(state, defs, 0, 0, 2); }
    catch (const std::invalid_argument&) {
        require(state.tiles[0].unit && !state.tiles[2].unit, "Invalid index partially moved unit");
        return;
    }
    throw std::runtime_error("Corrupt ownership index accepted");
}

void compare_state(std::istream& input, const CombatSnapshot& state, const CombatDefinitions& defs, int version) {
    require(count(input, "COUNTRIES", 100) == static_cast<int>(state.countries.size()), "Country count differs");
    for (int index = 0; index < 5; ++index) {
        expect(input, "COUNTRY");
        const int id = read<int>(input);
        require(id == index, "Country order differs");
        const auto& country = state.countries.at(id);
        require(country.relationship_group == read<int>(input), "Relationship differs");
        require(country.ai_controlled == (read<int>(input) != 0), "Control differs");
        require(std::bit_cast<std::uint32_t>(country.defense_bonus) == read<std::uint32_t>(input), "Defense differs");
        require(country.morale_pressure == read<int>(input), "Country morale differs");
        const int size = read<int>(input);
        require(size >= 0 && size <= state.grid.tile_count(), "Invalid territory count");
        std::vector<int> ordered;
        for (int item = 0; item < size; ++item) ordered.push_back(read<int>(input));
        require(country.territory_order == ordered, "Territory order differs for country " + std::to_string(id));
    }
    require(count(input, "TILES", 100000) == 441, "Missing frozen active tiles");
    std::vector<bool> seen(state.tiles.size(), false);
    for (int index = 0; index < 441; ++index) {
        expect(input, "TILE");
        const int id = read<int>(input);
        state.grid.require_tile(id);
        require(!seen[static_cast<std::size_t>(id)], "Duplicate tile");
        seen[static_cast<std::size_t>(id)] = true;
        const auto& tile = state.tiles.at(static_cast<std::size_t>(id));
        try {
            require(tile.active && tile.country == owner(read<int>(input)), "Tile owner differs");
            require(tile.terrain_id == read<int>(input), "Terrain differs");
            require(tile.fire == read<int>(input), "Fire differs");
            require(tile.objective == read<int>(input), "Objective differs");
            require(tile.capture_event == read<int>(input), "Capture event differs");
            require((tile.construction ? tile.construction->type : -1) == read<int>(input), "Building type differs");
            require((tile.construction ? tile.construction->level : 0) == read<int>(input), "Building level differs");
            require(tile.unit.has_value() == (read<int>(input) != 0), "Unit location differs");
            if (!tile.unit) continue;
            const auto& unit = *tile.unit;
            const auto& army = defs.armies.at(unit.definition_index);
            const std::vector<int> actual{army.type, static_cast<int>(army.category), army.grade,
                unit.strength, unit.maximum_strength, unit.movement, unit.veteran_level, unit.damage_experience,
                unit.base_morale, unit.morale_duration, unit.morale, unit.morale_situation, unit.fire, unit.fort_cooldown,
                unit.transported, unit.attack_blocked, unit.recovery_requested, unit.behavior, unit.pending_behavior,
                unit.behavior_round, unit.commander ? unit.commander->definition_id : -1};
            for (std::size_t field = 0; field < actual.size(); ++field) {
                const int expected = read<int>(input);
                require(actual[field] == expected, "Unit field " + std::to_string(field) + " differs: C++ "
                        + std::to_string(actual[field]) + ", original " + std::to_string(expected));
            }
            if (version >= 2) require(unit.death_event == read<int>(input), "Death trigger differs");
        } catch (const std::exception& error) {
            throw std::runtime_error("Tile " + std::to_string(id) + ": " + error.what());
        }
    }
    for (std::size_t id = 0; id < state.tiles.size(); ++id) require(state.tiles[id].active == seen[id], "Missing active tile");
    validate_territory_order(state);
}

void natural_outcome(const char* filename, const CombatSnapshot& position, BattleRulesContext context) {
    std::ifstream input(filename);
    require(input.good(), "Cannot open natural outcome observations");
    expect(input,"EW4-NATURAL-OUTCOME");
    require(read<int>(input) == 1, "Unsupported natural outcome fixture");
    expect(input,"CONTEXT");
    require(context.game_mode == read<int>(input) && context.round == read<int>(input)
            && context.round_limit == read<int>(input) && context.victory_mode == read<int>(input),
            "Loaded battle context differs");
    expect(input,"FLAGS");
    require(read<int>(input) == 0 && read<int>(input) == 0 && !context.player_won, "Expected ongoing natural battle");
    require(count(input,"COUNTRIES",100) == static_cast<int>(position.countries.size()), "Natural country count differs");
    for (const auto& [id,country] : position.countries) {
        expect(input,"COUNTRY");
        require(id == read<int>(input) && country.relationship_group == read<int>(input)
                && country.survival_mode == read<int>(input) && country.ai_controlled == (read<int>(input) != 0),
                "Natural loaded country rules differ");
        require(country_is_defeated(position,id) == (read<int>(input) != 0)
                && country_objective_count(position,id) == read<int>(input), "Natural country predicate differs");
        require(static_cast<int>(country.territory_order.size()) == read<int>(input), "Natural territory count differs");
        for (const int tile : country.territory_order) require(tile == read<int>(input), "Natural territory order differs");
    }
    const int unit_count = count(input,"UNITS",10000);
    int compared = 0;
    for (std::size_t id = 0; id < position.tiles.size(); ++id) {
        const auto& unit = position.tiles[id].unit;
        if (!unit) continue;
        expect(input,"UNIT");
        require(static_cast<int>(id) == read<int>(input) && unit->objective == read<int>(input)
                && unit->fort_cooldown == read<int>(input), "Natural unit objective/cooldown differs");
        ++compared;
    }
    require(compared == unit_count, "Natural unit count differs");
    expect(input,"RESULT");
    const bool ended = refresh_battle_result(position,context);
    require(ended == (read<int>(input) != 0) && context.player_won.has_value() == (read<int>(input) != 0)
            && context.player_won.value_or(false) == (read<int>(input) != 0), "Natural battle outcome differs");
    expect(input,"END");
    input >> std::ws;
    require(input.eof(), "Trailing natural outcome content");
    std::cout << "Loaded and moved natural position: five country predicates, 31 unit fields and battle outcome matched\n";
}

void natural_arrival(const char* filename, const CombatSnapshot& position, const BattleRulesContext& battle) {
    std::ifstream input(filename);
    require(input.good(),"Cannot open natural arrival observations");
    expect(input,"EW4-NATURAL-ARRIVAL");
    require(read<int>(input) == 1,"Wrong natural arrival version");
    require(count(input,"COUNTRIES",100) == static_cast<int>(position.countries.size()),"Natural arrival countries differ");
    for (const auto& [id,country] : position.countries) {
        expect(input,"COUNTRY");
        require(read<int>(input) == id && read<int>(input) == static_cast<int>(country.capture_warning_issued),
                "Natural capture warning differs");
    }
    require(count(input,"EVENTS",5000) == static_cast<int>(battle.events.size()),"Natural event count differs");
    for (const auto& event : battle.events) {
        expect(input,"EVENT");
        const std::array fields{event.id,event.trigger_kind,event.effect,event.condition_word,event.dialogue_id,event.target_tile};
        for (const int value : fields) require(value == read<int>(input),"Natural event field differs");
        for (const char value : event.country_name) {
            require(static_cast<unsigned char>(value) == read<int>(input),"Natural event country name differs");
        }
        require(static_cast<int>(event.consumed) == read<int>(input),"Natural event consumed flag differs");
    }
    expect(input,"END");
    input >> std::ws;
    require(input.eof(),"Trailing natural arrival content");
    std::cout << "Loaded and moved natural position: " << battle.events.size() << " event records and five capture warnings matched\n";
}

void natural(int argc, char** argv) {
    std::ifstream input(argv[1]), catalog_input(argv[2]);
    require(input.is_open() && catalog_input.is_open(), "Cannot open natural replay inputs");
    const auto catalog = ew4::content::read_combat_catalog(catalog_input);
    const auto world = ew4::reference::read_world_map(ew4::tools::read_file(argv[3]));
    const auto saved = ew4::reference::read_saved_battle(ew4::tools::read_file(argv[4]));
    const auto& battle = saved.battle;
    auto position = ew4::content::initialize_combat_snapshot(battle, world, catalog);
    auto battle_rules = ew4::content::initialize_battle_rules(battle,
        static_cast<int>(saved.header.game_mode),static_cast<int>(saved.header.game_round));
    BattleRandom random;
    ew4::rules::PlatformRandom random_platform;
    validate_territory_order(position);
    expect(input, "EW4-MOVEMENT-ACTION");
    const int version = read<int>(input);
    require(version == 1 || version == 2, "Wrong fixture version");
    expect(input, "BASE"); expect(input, "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288");
    require(count(input, "MOVES", 100) == 2, "Missing natural move");
    for (int move = 0; move < 2; ++move) {
        expect(input, "SOURCE"); require(read<std::string>(input).size() == 64, "Missing source hash");
        expect(input, "BEFORE"); compare_state(input, position, catalog.definitions,version);
        expect(input, "COMMAND"); const int source = read<int>(input), target = read<int>(input);
        const auto result = execute_movement(position, catalog.definitions, 0, source, target,battle_rules,random, random_platform);
        require(result.status == MovementStatus::applied, "Natural movement not applied");
        require(count(input, "PATH", 4000) == static_cast<int>(result.path.size()), "Path size differs");
        for (const int tile : result.path) require(tile == read<int>(input), "Path differs");
        require(count(input, "CHANGES", 5372) == static_cast<int>(result.territory_changes.size()), "Claim count differs");
        for (const auto& change : result.territory_changes) {
            expect(input, "CHANGE");
            require(change.tile == read<int>(input) && change.before == owner(read<int>(input))
                    && change.after == owner(read<int>(input)), "Claim order/owner differs");
        }
        expect(input, "AFTER"); compare_state(input, position, catalog.definitions,version);
    }
    expect(input, "END"); input >> std::ws; require(input.eof(), "Unexpected trailing fixture content");
    std::cout << "Two natural commands: all 441 active tiles, 31 units, 5 ordered territory lists and route/claims matched before/after\n";
    if (argc >= 6) natural_outcome(argv[5],position,battle_rules);
    if (argc == 7) natural_arrival(argv[6],position,battle_rules);
}
}

int main(int argc, char** argv) {
    try {
        if (argc == 1) embedded();
        else if (argc >= 5 && argc <= 7) natural(argc,argv);
        else throw std::invalid_argument("Usage: movement-action-test [observations catalog world initial-save [outcome-observations [arrival-observations]]]");
        std::cout << "Movement action checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
