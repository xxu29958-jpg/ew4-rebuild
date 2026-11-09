#include "content/combat_position.hpp"
#include "rules/attack_targets.hpp"
#include "rules/morale.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;

void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}
CombatUnitSnapshot soldier() { return {0, 50, 70, 0, 0, 0, {}, 6, false}; }
CombatDefinitions definitions() {
    CombatDefinitions result;
    result.armies.push_back({0, ArmyCategory::infantry, 0, 1, 6, 0, 1, 1});
    result.commanders[900] = {{-1,-1,-1,-1}};
    result.terrain_type_by_id[0] = 0;
    result.terrain_penalties[0] = {0,0,0};
    return result;
}
CombatSnapshot neighborhood(int center, int mask, bool owner_present, const std::array<int,6>& codes) {
    CombatSnapshot result{{5,5}, std::vector<CombatTileSnapshot>(25), {{0,{0,false,0}}, {1,{1,true,0}}, {2,{4,true,0}}}};
    auto& tile = result.tiles.at(static_cast<std::size_t>(center));
    tile.active = true;
    if (owner_present) tile.country = 0;
    tile.unit = soldier();
    const auto neighbors = result.grid.neighbors(center);
    for (std::size_t i = 0; i < neighbors.size(); ++i) {
        if (neighbors[i] < 0) continue;
        auto& adjacent = result.tiles.at(static_cast<std::size_t>(neighbors[i]));
        adjacent.active = (mask & (1 << i)) != 0;
        const int code = codes[i];
        require(code >= 0 && code <= 4, "Invalid observed neighbor code");
        if (code != 4) adjacent.country = code > 1 ? code - 1 : 0;
        if (code != 0 && code != 4) adjacent.unit = soldier();
    }
    return result;
}
std::array<int,4> state(const CombatUnitSnapshot& unit) {
    return {unit.base_morale, unit.morale_duration, unit.morale, unit.morale_situation};
}
void reset(CombatUnitSnapshot& unit, int base, int duration, int situation) {
    unit.base_morale = base;
    unit.morale_duration = duration;
    unit.morale_situation = situation;
    unit.morale = 777; // Detect paths that deliberately do not republish morale.
}

void embedded() {
    auto data = definitions();
    auto unit = soldier();
    CombatCountrySnapshot country{0,false,0,2};
    reset(unit, 1, 2, 2);
    recalculate_morale(unit, data, country);
    require(state(unit) == std::array<int,4>{1,2,-2,2}, "Combined penalty must clamp before adding base morale");
    set_morale(unit, data, 1);
    require(state(unit) == std::array<int,4>{1,3,1,2}, "Natural kill morale setter differs");
    require(!set_morale_situation(unit, data, country, 2), "Unchanged situation should be ignored");
    require(unit.morale == 1, "Unchanged situation republished effective morale");
    unit.morale_duration = 2;
    unit.morale = 777;
    require(!set_morale_situation(unit, data, country, 2) && unit.morale == 777,
            "Same-situation no-op lost original cached-state behavior");
    require(set_morale_situation(unit, data, country, 1) && unit.morale == -1, "Changed situation did not refresh");
    add_morale(unit, data, -8);
    require(state(unit) == std::array<int,4>{-3,3,-3,1}, "Morale addition floor differs");
    add_morale(unit, data, 8);
    require(state(unit) == std::array<int,4>{1,3,1,1}, "Morale addition ceiling differs");
    unit.commander = CommanderSnapshot{900,{},1,{-1,-1}};
    data.commanders[900].skills = {3,22,-1,-1};
    set_morale(unit, data, -2);
    require(state(unit) == std::array<int,4>{-2,3,0,1}, "Skill 3 changed base morale or failed to protect effective morale");
    unit.base_morale = 1;
    unit.morale_duration = 2;
    unit.morale_situation = 0;
    data.commanders[900].skills = {22,3,-1,-1};
    recalculate_morale(unit, data, country);
    require(unit.morale == 1, "Active skill 22 should exempt country pressure");
    unit.commander->active_skill_count = 0;
    recalculate_morale(unit, data, country);
    require(unit.morale == 0, "Inactive skills must not protect morale");

    unit.commander.reset();
    reset(unit,1,3,1);
    advance_morale_turn(unit,data,country);
    require(state(unit) == std::array<int,4>{1,2,-1,1}, "First turn did not expire penalty immunity");
    advance_morale_turn(unit,data,country);
    require(state(unit) == std::array<int,4>{1,1,-1,1}, "Morale expired a turn early");
    advance_morale_turn(unit,data,country);
    require(state(unit) == std::array<int,4>{0,0,-2,1}, "Expiration did not clear base before recalculation");
    reset(unit,1,0,0);
    advance_morale_turn(unit,data,country);
    require(state(unit) == std::array<int,4>{1,0,0,0}, "Already-zero timer incorrectly cleared base");
    reset(unit,-1,-1,0);
    advance_morale_turn(unit,data,country);
    require(state(unit) == std::array<int,4>{-1,-1,-2,0}, "Negative timer should remain unchanged");

    auto position = neighborhood(12,63,true,{2,0,0,2,0,0});
    require(has_opposed_enemies(position,12) && !is_surrounded(position,12), "Opposite pair predicate differs");
    position = neighborhood(12,63,true,{2,2,2,2,2,2});
    require(is_surrounded(position,12), "Six enemies should enclose");
    position = neighborhood(12,63,true,{3,3,3,3,3,3});
    require(has_opposed_enemies(position,12) && !is_surrounded(position,12), "Neutral-group asymmetry was normalized");
    position = neighborhood(12,0,true,{0,0,0,0,0,0});
    require(is_surrounded(position,12), "No active neighbors must retain original vacuous enclosure");
    position = neighborhood(12,63,false,{2,2,2,2,2,2});
    require(!has_opposed_enemies(position,12) && !is_surrounded(position,12), "Unowned source should fail both queries");

    // One authoritative unit feeds morale changes, attack legality and damage.
    position = neighborhood(12,63,true,{2,0,0,0,0,0});
    auto& attacker = *position.tiles[12].unit;
    set_morale(attacker,data,-3);
    require(attack_targets(position,data,12).empty(), "Broken morale still allowed attacks");
    require(has_available_action(position,12), "Original can-act fallback quirk changed");
    require(resolve_damage_unit(position,data,12).morale == -3, "Damage input read stale morale");
    set_morale(attacker,data,1);
    require(!attack_targets(position,data,12).empty() && resolve_damage_unit(position,data,12).morale == 1,
            "Restored morale did not reach attack and damage consumers");
    const auto target = position.grid.neighbors(12)[0];
    set_morale(*position.tiles.at(static_cast<std::size_t>(target)).unit,data,-3);
    require(!resolve_damage_exchange(position,data,12,target).counterattack_eligible, "Broken defender counterattacked");

    position = neighborhood(12,63,true,{2,0,0,2,0,0});
    auto changed = update_neighbor_morale(position,data,12);
    require(changed == std::vector<int>{12} && position.tiles[12].unit->morale == -1, "Opposed situation update differs");
    position.tiles.at(static_cast<std::size_t>(position.grid.neighbors(12)[0])).unit.reset();
    changed = update_neighbor_morale(position,data,12);
    require(changed == std::vector<int>{12} && position.tiles[12].unit->morale == 0, "Death-neighbor refresh did not clear penalty");

    // A later affected unit has a bad commander reference. The earlier center
    // would change, but the whole neighborhood update must fail without writes.
    position = neighborhood(12,63,true,{2,0,0,2,0,0});
    const auto neighbor_id = position.grid.neighbors(12)[0];
    auto& invalid = *position.tiles.at(static_cast<std::size_t>(neighbor_id)).unit;
    invalid.morale_situation = 2;
    invalid.base_morale = -1;
    invalid.commander = CommanderSnapshot{999,{},1,{-1,-1}};
    const auto before_center = state(*position.tiles[12].unit);
    const auto before_invalid = state(invalid);
    bool rejected = false;
    try { (void)update_neighbor_morale(position,data,12); } catch (const std::exception&) { rejected = true; }
    require(rejected && state(*position.tiles[12].unit) == before_center && state(invalid) == before_invalid,
            "Failed neighborhood update partly changed the position");
}

template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Malformed/truncated morale observation");
    return value;
}
void expect(std::istream& input, const char* word) { require(read<std::string>(input) == word, std::string("Expected ") + word); }
template<std::size_t N> std::array<int,N> values(std::istream& input) {
    std::array<int,N> result;
    for (auto& value : result) value = read<int>(input);
    return result;
}
struct Profile { int active; std::array<int,4> skills; };
void apply_profile(CombatUnitSnapshot& unit, CombatDefinitions& data, const Profile& profile) {
    if (profile.active < 0) unit.commander.reset();
    else {
        unit.commander = CommanderSnapshot{900,{},profile.active,{-1,-1}};
        data.commanders[900].skills = profile.skills;
    }
}
int section(std::istream& input, const char* name, int expected) {
    expect(input,name);
    const int count = read<int>(input);
    require(count == expected, std::string("Incomplete coverage: ") + name);
    return count;
}

void natural_turns(const char* path) {
    std::ifstream input(path);
    expect(input,"EW4-MORALE-TURNS");
    require(read<int>(input) == 1,"Unsupported natural turn observation version");
    expect(input,"TRACE");
    require(read<std::string>(input).size() == 64,"Missing natural turn source hash");
    expect(input,"CALLS");
    const int count = read<int>(input);
    require(count > 0 && count < 100000,"Invalid natural call count");
    auto data = definitions();
    auto unit = soldier();
    CombatCountrySnapshot country{0,false,0};
    int turns = 0;
    int recalculations = 0;
    int expirations = 0;
    for (int index = 0; index < count; ++index) {
        const auto operation = read<std::string>(input);
        const auto row = values<14>(input);
        apply_profile(unit,data,{row[0],{row[1],row[2],row[3],row[4]}});
        country.morale_pressure = row[5];
        reset(unit,row[6],row[7],row[9]);
        unit.morale = row[8];
        if (operation == "turn") {
            advance_morale_turn(unit,data,country);
            ++turns;
            if (row[7] == 1 && row[11] == 0) ++expirations;
        } else if (operation == "recalculate") {
            recalculate_morale(unit,data,country);
            ++recalculations;
        } else throw std::runtime_error("Unknown natural morale call");
        require(state(unit) == std::array<int,4>{row[10],row[11],row[12],row[13]},
                "Natural morale call differs at " + std::to_string(index));
    }
    // A turn contains one recalculation, but movement/events may legitimately
    // add other recalculations to the same recording. The exporter verifies
    // each nested pair; replay every additional observed call as well.
    require(turns > 0 && recalculations >= turns,"Incomplete natural turn/recalculation pairs");
    expect(input,"END");
    std::string trailing;
    require(!(input >> trailing),"Trailing natural turn observations");
    std::cout << "PASS: " << turns << " natural turn morale updates, " << recalculations
              << " recalculations, " << expirations << " expirations\n";
}

void original(char** argv) {
    std::ifstream input(argv[1]);
    expect(input,"EW4-MORALE");
    require(read<int>(input) == 1, "Unsupported morale observation version");
    expect(input,"TRACE");
    require(read<std::string>(input).size() == 64, "Missing source hash");
    std::array<Profile,8> profiles;
    for (int i = 0, count = section(input,"PROFILES",8); i < count; ++i) {
        require(read<int>(input) == i, "Profile identity differs");
        profiles.at(static_cast<std::size_t>(i)) = {read<int>(input),values<4>(input)};
    }
    auto data = definitions();
    auto unit = soldier();
    CombatCountrySnapshot country{0,false,0};
    for (int i = 0, count = section(input,"RECALCULATE",7680); i < count; ++i) {
        const auto row = values<9>(input);
        apply_profile(unit,data,profiles.at(static_cast<std::size_t>(row[0])));
        reset(unit,row[1],row[2],row[3]);
        country.morale_pressure = row[4];
        recalculate_morale(unit,data,country);
        require(state(unit) == std::array<int,4>{row[5],row[6],row[7],row[8]}, "Original morale calculation differs at " + std::to_string(i));
    }
    for (int i = 0, count = section(input,"OPERATIONS",880); i < count; ++i) {
        const auto operation = read<std::string>(input);
        const auto row = values<7>(input);
        apply_profile(unit,data,profiles.at(static_cast<std::size_t>(row[0])));
        reset(unit,row[1],2,2);
        country.morale_pressure = 3;
        if (operation == "set") set_morale(unit,data,row[2]);
        else if (operation == "add") add_morale(unit,data,row[2]);
        else if (operation == "situation") (void)set_morale_situation(unit,data,country,row[2]);
        else throw std::runtime_error("Unknown original morale operation");
        require(state(unit) == std::array<int,4>{row[3],row[4],row[5],row[6]}, "Original morale operation differs at " + std::to_string(i));
    }
    for (int i = 0, count = section(input,"NEIGHBORS",17652); i < count; ++i) {
        const auto row = values<11>(input);
        const auto position = neighborhood(row[0],row[1],row[2] != 0,{row[3],row[4],row[5],row[6],row[7],row[8]});
        require(has_opposed_enemies(position,row[0]) == (row[9] != 0) && is_surrounded(position,row[0]) == (row[10] != 0),
                "Original neighbor predicate differs at " + std::to_string(i));
    }
    for (int i = 0, count = section(input,"UPDATES",9); i < count; ++i) {
        const auto row = values<12>(input);
        auto position = neighborhood(12,63,true,{row[1],row[2],row[3],row[4],row[5],row[6]});
        position.countries.at(0).morale_pressure = 2;
        reset(*position.tiles[12].unit,1,2,row[0]);
        const auto changed = update_neighbor_morale(position,data,12);
        const bool center_changed = std::find(changed.begin(),changed.end(),12) != changed.end();
        require(center_changed == (row[7] != 0) && state(*position.tiles[12].unit) == std::array<int,4>{row[8],row[9],row[10],row[11]},
                "Original neighborhood writer differs at " + std::to_string(i));
    }
    std::ifstream catalog_input(argv[2]);
    const auto catalog = content::read_combat_catalog(catalog_input);
    const auto world = reference::read_world_map(tools::read_file(argv[3]));
    const auto saved = reference::read_saved_battle(tools::read_file(argv[4]));
    const auto loaded = content::initialize_combat_snapshot(saved.battle,world,catalog);
    const int live_count = section(input,"LIVE",static_cast<int>(saved.battle.armies.size()));
    require(live_count > 0, "No natural unit coverage");
    std::set<int> seen;
    for (int i = 0; i < live_count; ++i) {
        const auto row = values<10>(input);
        require(seen.insert(row[0]).second, "Duplicate natural unit");
        const auto& tile = loaded.tiles.at(static_cast<std::size_t>(row[0]));
        const auto& owner = loaded.countries.at(tile.country.value());
        require(state(tile.unit.value()) == std::array<int,4>{row[1],row[2],row[3],row[4]}
                && tile.unit->strength == row[5] && owner.relationship_group == row[6] && owner.morale_pressure == row[7],
                "Natural loaded morale state differs at " + std::to_string(row[0]));
        require(has_opposed_enemies(loaded,row[0]) == (row[8] != 0) && is_surrounded(loaded,row[0]) == (row[9] != 0),
                "Natural neighborhood predicate differs");
    }
    expect(input,"END");
    std::string trailing;
    require(!(input >> trailing), "Trailing morale observations");
    std::cout << "PASS: 7680 calculations, 880 operations, 17652 unique neighborhoods, 9 updates, " << live_count << " natural units\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) embedded();
        else if (argc == 3 && std::string(argv[1]) == "--turns") natural_turns(argv[2]);
        else if (argc == 5) original(argv);
        else throw std::runtime_error("Usage: morale-test [observation catalog world save] | --turns observation");
        std::cout << "PASS: morale state, skill exemptions, attack/damage consumers and neighbor updates\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
