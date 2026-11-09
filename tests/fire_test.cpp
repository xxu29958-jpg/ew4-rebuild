#include "rules/fire.hpp"
#include "rules/attack_targets.hpp"
#include "content/combat_position.hpp"
#include "file_bytes.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <set>

namespace {
using namespace ew4::rules;
void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Malformed/truncated original fire fixture");
    return value;
}
void expect(std::istream& input, const char* value) {
    require(read<std::string>(input) == value,std::string("Expected ") + value);
}
void section(std::istream& input, const char* name, int expected) {
    expect(input,name);
    require(read<int>(input) == expected,std::string("Incomplete coverage for ") + name);
}
CombatDefinitions definitions() {
    CombatDefinitions data;
    data.armies.push_back({0,ArmyCategory::infantry,0,1,5,0,1,1});
    data.armies.push_back({15,ArmyCategory::navy,0,1,5,3,1,1});
    data.commanders[900] = {{-1,-1,-1,-1}};
    data.items[900] = {16,5,4}; // Original presence query ignores the target category.
    data.terrain_type_by_id = {{0,0},{1,1}};
    data.terrain_penalties = {{0,{0,0,0}},{1,{0,0,0}}};
    return data;
}
CombatUnitSnapshot unit(int hp = 100, int maximum = 100) {
    return {0,hp,maximum,0,0,0,{},6,false};
}
CombatTileSnapshot target(CombatDefinitions& data, int terrain, int built, int vegetation, int kind,
                          int profile, int ground_fire, int unit_fire) {
    CombatTileSnapshot tile;
    tile.active = true; tile.terrain_id = terrain; tile.vegetation = vegetation; tile.fire = ground_fire;
    if (built) tile.construction = ConstructionSnapshot{0,1};
    if (kind) {
        tile.unit = unit();
        tile.unit->definition_index = kind == 2 ? 1 : 0;
        tile.unit->transported = kind == 3;
        tile.unit->fire = unit_fire;
        if (profile) {
            tile.unit->commander = CommanderSnapshot{900,{},profile == 3 || profile == 7 ? 1 : 4,{-1,-1}};
            data.commanders[900].skills = {-1,-1,-1,-1};
            if (profile == 2) data.commanders[900].skills[0] = 2;
            if (profile == 3 || profile == 7) data.commanders[900].skills[1] = 2;
            if (profile == 4 || profile == 6) tile.unit->commander->items[0] = 900;
            if (profile == 5) tile.unit->commander->items[1] = 900;
            data.items[900].function = profile == 6 ? 15 : 16;
        }
    }
    return tile;
}

void embedded() {
    auto data = definitions();
    BattleRandom random(1);
    auto soldier = unit(); soldier.fire = 3;
    finish_unit_fire_and_actions(soldier,random);
    require(soldier.strength == 92 && soldier.fire == 2 && soldier.movement == 0 && soldier.attack_blocked
            && random.state() == 2745024,"Original isolated unit-end sample differs");
    soldier = unit(1); soldier.fire = 3;
    finish_unit_fire_and_actions(soldier,random);
    require(soldier.strength == 1,"Fire killed a live unit");
    soldier = unit(0); soldier.fire = 1;
    const auto before_dead = random.state();
    finish_unit_fire_and_actions(soldier,random);
    require(soldier.strength == 0 && soldier.fire == 0 && random.state() != before_dead,"Dead unit fire did not consume its draw");
    soldier = unit();
    const auto before_clear = random.state();
    finish_unit_fire_and_actions(soldier,random);
    require(random.state() == before_clear && soldier.movement == 0 && soldier.attack_blocked,"No-fire action consumption differs");
    auto sea = target(data,1,0,0,0,0,0,0);
    random.restore_state(0); // Original first draw is 38, outside weapon3 buckets.
    require(!apply_weapon_fire(sea,data,3,random),"Ordinary miss created fire");
    auto protected_tile = target(data,0,0,0,1,4,0,0);
    const auto before_protection = random.state();
    require(!apply_weapon_fire(protected_tile,data,4,random) && random.state() == before_protection,
            "Item16 did not protect before RNG regardless of target category");
    protected_tile.unit->commander->items[0] = 999;
    bool failed = false;
    try { (void)apply_weapon_fire(protected_tile,data,4,random); } catch (const std::exception&) { failed = true; }
    require(failed && random.state() == before_protection && protected_tile.fire == 0,"Bad definition partly changed fire/RNG");

    // Structural branch from both ABIs. The level setter needs original render
    // objects, so this is an independent regression, not an original live run.
    CombatTileSnapshot burning_building;
    burning_building.construction = ConstructionSnapshot{4,4};
    burning_building.fire = 3;
    burning_building.unit = unit();
    random.restore_state(19); // Established draws: 0 then 31.
    require(advance_tile_fire(burning_building,random)
            && burning_building.construction->level == 1
            && burning_building.unit->strength == 92 && burning_building.fire == 2
            && random.state() == 1411901507365ULL,
            "Burning type4 building must drop to level1 before ground decay");
    burning_building.construction->level = 4;
    burning_building.fire = 0;
    burning_building.unit->fire = 1;
    random.restore_state(19);
    finish_unit_fire_and_actions(*burning_building.unit,random);
    const auto after_unit = random.state();
    require(!advance_tile_fire(burning_building,random)
            && burning_building.construction->level == 4 && random.state() == after_unit,
            "Already extinguished unit fire incorrectly degraded its building");

    CombatSnapshot position{{2,1},std::vector<CombatTileSnapshot>(2),{{0,{0,false,0}},{1,{1,true,0}}}};
    position.tiles[0] = target(data,0,0,0,1,0,0,0); position.tiles[0].country = 0;
    position.tiles[1] = target(data,0,0,0,1,0,0,0); position.tiles[1].country = 1;
    require(!attack_targets(position,data,0).empty(),"Synthetic attack setup invalid");
    finish_unit_fire_and_actions(*position.tiles[0].unit,random);
    require(attack_targets(position,data,0).empty(),"End-turn fire/action writer did not reach attack consumer");
}

void original(const char* path) {
    std::ifstream input(path);
    expect(input,"EW4-FIRE"); require(read<int>(input) == 1,"Wrong fire observation version");
    expect(input,"LIB");
    require(read<std::string>(input) == "9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b","Wrong reference SO");
    BattleRandom random;
    section(input,"SEEDS",100);
    for (int index = 0; index < 100; ++index) {
        const auto roll = read<int>(input); const auto seed = read<std::uint64_t>(input);
        require(roll == index,"Missing original RNG outcome");
        random.restore_state(seed); require(random.draw(100) == roll,"Reference controlled seed differs");
    }
    auto data = definitions();
    section(input,"IGNITION",18560);
    for (int index = 0; index < 18560; ++index) {
        std::array<int,8> row; for (auto& value : row) value = read<int>(input);
        const auto seed = read<std::uint64_t>(input);
        const auto expected = read<int>(input); const auto ground_fire = read<int>(input); const auto unit_fire = read<int>(input);
        const auto expected_rng = read<std::uint64_t>(input);
        auto tile = target(data,row[1],row[2],row[3],row[4],row[5],row[6],row[7]);
        random.restore_state(seed);
        const bool result = apply_weapon_fire(tile,data,row[0],random);
        require(result == (expected != 0) && tile.fire == ground_fire && (tile.unit ? tile.unit->fire : row[7]) == unit_fire
                && random.state() == expected_rng,"Original ignition differs at " + std::to_string(index));
    }
    section(input,"UNIT_TURN",24000);
    for (int index = 0; index < 24000; ++index) {
        const auto fire = read<int>(input); const auto maximum = read<int>(input); const auto hp = read<int>(input);
        const auto seed = read<std::uint64_t>(input);
        const auto expected_hp = read<int>(input); const auto expected_fire = read<int>(input);
        const auto movement = read<int>(input); const auto blocked = read<int>(input); const auto expected_rng = read<std::uint64_t>(input);
        auto soldier = unit(hp,maximum); soldier.fire = fire; random.restore_state(seed);
        finish_unit_fire_and_actions(soldier,random);
        require(soldier.strength == expected_hp && soldier.fire == expected_fire && soldier.movement == movement
                && soldier.attack_blocked == (blocked != 0) && random.state() == expected_rng,
                "Original unit fire turn differs at " + std::to_string(index));
    }
    section(input,"DIRECT_DAMAGE",240);
    for (int index = 0; index < 240; ++index) {
        const auto fire = read<int>(input); const auto maximum = read<int>(input); const auto hp = read<int>(input);
        const auto expected = read<int>(input); auto soldier = unit(hp,maximum);
        apply_fire_damage(soldier,fire);
        require(soldier.strength == expected,"Original direct fire damage differs at " + std::to_string(index));
    }
    section(input,"EMPTY_TILE_TURN",600);
    for (int index = 0; index < 600; ++index) {
        const auto fire = read<int>(input); const auto seed = read<std::uint64_t>(input);
        const auto expected_fire = read<int>(input); const auto expected_rng = read<std::uint64_t>(input);
        CombatTileSnapshot tile; tile.fire = fire; random.restore_state(seed);
        require(!advance_tile_fire(tile,random) && tile.fire == expected_fire && random.state() == expected_rng,
                "Original empty tile fire decay differs");
    }
    section(input,"UNIT_SAVE",6);
    for (int index = 0; index < 6; ++index) {
        const auto original_fire = read<int>(input); const auto stored_fire = read<int>(input);
        require(original_fire == stored_fire,"Original unit fire byte31 assumption differs");
    }
    expect(input,"END"); std::string trailing; require(!(input >> trailing),"Trailing fire observations");
    std::cout << "PASS: 18560 original ignition calls, 24000 unit turns, 240 damage calls, 600 empty tile turns, 6 saved fire fields\n";
}

void natural(const char* path, const char* catalog_path, const char* world_path, const char* save_path) {
    std::ifstream input(path);
    std::ifstream catalog_input(catalog_path);
    const auto catalog = ew4::content::read_combat_catalog(catalog_input);
    auto data = catalog.definitions;
    const auto world = ew4::reference::read_world_map(ew4::tools::read_file(world_path));
    const auto saved = ew4::reference::read_saved_battle(ew4::tools::read_file(save_path));
    const auto loaded = ew4::content::initialize_combat_snapshot(saved.battle,world,catalog);
    expect(input,"EW4-FIRE-NATURAL");
    require(read<int>(input) == 2,"Wrong natural fire version");
    expect(input,"TRACE");
    require(read<std::string>(input).size() == 64,"Missing trace hash");
    expect(input,"INITIAL");
    const auto initial_count = read<int>(input);
    int active_tiles = 0;
    for (const auto& tile : loaded.tiles) if (tile.active) ++active_tiles;
    require(initial_count == active_tiles && initial_count > 0,"Incomplete initial map coverage");
    std::set<int> initial_ids;
    for (int index = 0; index < initial_count; ++index) {
        const auto id = read<int>(input);
        require(initial_ids.insert(id).second,"Repeated initial tile");
        const auto& tile = loaded.tiles.at(static_cast<std::size_t>(id));
        const auto ground = read<int>(input);
        const auto present = read<int>(input);
        const auto fire = read<int>(input);
        const auto transported = read<int>(input);
        require(tile.active && tile.fire == ground && tile.unit.has_value() == (present != 0)
                && (!tile.unit || (tile.unit->fire == fire && tile.unit->transported == (transported != 0))),
                "Saved fire/transport differs from original live tile " + std::to_string(id));
    }
    expect(input,"IGNITION");
    const auto ignitions = read<int>(input);
    require(ignitions > 0,"No natural ignition calls");
    BattleRandom random;
    for (int index = 0; index < ignitions; ++index) {
        const auto weapon = read<int>(input);
        CombatTileSnapshot tile;
        tile.terrain_id = read<int>(input);
        if (read<int>(input)) tile.construction = ConstructionSnapshot{0,1};
        tile.vegetation = read<int>(input);
        tile.fire = read<int>(input);
        const auto present = read<int>(input);
        const auto category = read<int>(input);
        auto soldier = unit();
        soldier.strength = read<int>(input);
        soldier.maximum_strength = read<int>(input);
        soldier.fire = read<int>(input);
        soldier.transported = read<int>(input) != 0;
        const auto active = read<int>(input);
        std::array<int,4> skills;
        for (auto& skill : skills) skill = read<int>(input);
        std::array<int,2> items;
        for (auto& item : items) item = read<int>(input);
        if (present) {
            soldier.definition_index = data.armies.size();
            data.armies.push_back({0,static_cast<ArmyCategory>(category),0,1,1,0,1,1});
            if (active >= 0) {
                data.commanders[-900] = {skills};
                soldier.commander = CommanderSnapshot{-900,{},active,items};
            }
            tile.unit = soldier;
        }
        random.restore_state(read<std::uint64_t>(input));
        const auto expected = read<int>(input);
        const auto expected_ground = read<int>(input);
        const auto expected_unit = read<int>(input);
        const auto expected_rng = read<std::uint64_t>(input);
        require(apply_weapon_fire(tile,data,weapon,random) == (expected != 0)
                && tile.fire == expected_ground && (tile.unit ? tile.unit->fire : 0) == expected_unit
                && random.state() == expected_rng,"Natural ignition differs at " + std::to_string(index));
    }
    int turn_count = 0;
    int burning_count = 0;
    for (const char* name : {"UNIT_TURN", "DIRECT_DAMAGE"}) {
        expect(input,name);
        const auto count = read<int>(input);
        require(count >= 0,"Negative natural call count");
        const bool turn = std::string(name) == "UNIT_TURN";
        if (turn) { require(count > 0,"No natural unit turns"); turn_count = count; }
        for (int index = 0; index < count; ++index) {
            const auto argument = read<int>(input);
            auto soldier = unit();
            soldier.strength = read<int>(input);
            soldier.maximum_strength = read<int>(input);
            soldier.fire = read<int>(input);
            soldier.movement = read<int>(input);
            soldier.attack_blocked = read<int>(input) != 0;
            random.restore_state(read<std::uint64_t>(input));
            const auto hp = read<int>(input);
            const auto fire = read<int>(input);
            const auto movement = read<int>(input);
            const auto blocked = read<int>(input);
            const auto rng = read<std::uint64_t>(input);
            if (turn) {
                if (soldier.fire > 0) ++burning_count;
                finish_unit_fire_and_actions(soldier,random);
            } else {
                apply_fire_damage(soldier,argument);
            }
            require(soldier.strength == hp && soldier.fire == fire && soldier.movement == movement
                    && soldier.attack_blocked == (blocked != 0) && random.state() == rng,
                    std::string("Natural ") + name + " differs at " + std::to_string(index));
        }
    }
    expect(input,"END");
    std::string trailing;
    require(!(input >> trailing),"Trailing natural fire observations");
    std::cout << "PASS: " << ignitions << " natural ignition calls, " << turn_count
              << " unit turns (" << burning_count << " burning)\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) embedded();
        else if (argc == 2) original(argv[1]);
        else if (argc == 5) natural(argv[1],argv[2],argv[3],argv[4]);
        else throw std::runtime_error("Usage: fire-test [original matrix | natural observations catalog world initial-save]");
        std::cout << "PASS: fire states, action consumption, nonlethal damage and RNG\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n'; return 1;
    }
}
