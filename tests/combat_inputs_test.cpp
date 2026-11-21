#include "rules/combat_inputs.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

void verify_query_fixture(const char* path, const char* catalog);

namespace {
using namespace ew4::rules;
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

CombatDefinitions definitions() {
    CombatDefinitions data;
    data.armies = {
        {15, ArmyCategory::navy, 0, 1, 11, 3, 1, 2},
        {14, ArmyCategory::navy, 0, 2, 10, 3, 1, 1},
        {21, ArmyCategory::fort, 0, 1, 11, 3, 1, 2},
        {15, ArmyCategory::navy, 0, 2, 11, 3, 1, 2},
        {3, ArmyCategory::infantry, 1, 3, 8, 1, 1, 1},
        {0, ArmyCategory::infantry, 0, 3, 6, 0, 1, 1},
        {2, ArmyCategory::infantry, 0, 4, 6, 0, 1, 1},
        {12, ArmyCategory::artillery, 0, 1, 11, 3, 1, 2}
    };
    data.commanders = {{2401, {{16, 18, 20, 36}}}, {7201, {{29, 16, -1, -1}}},
                       {13302, {{18, -1, -1, -1}}}, {9401, {{23, -1, -1, -1}}}};
    data.items = {{5, {3, 150, -1}}, {44, {11, 2, 3}}, {45, {10, 2, 4}}};
    data.terrain_type_by_id = {{0, 0}, {1, 1}, {3, 3}, {4, 3}, {5, 3}, {8, 5}, {9, 6}};
    data.terrain_penalties = {{0, {0, 0, 0}}, {1, {0, 0, 0}}, {2, {0, 10, 5}},
                              {3, {0, 20, 10}}, {4, {5, 5, 5}}, {5, {0, 5, 10}}, {6, {0, 10, 20}}};
    data.construction_avoid = {{0, {3, 6, 9, 12, 15, 18, 20}}, {3, {3, 6, 9}}, {4, {0, 0, 0}}};
    data.installation_penalties = {{0, {20, 0, 0}}, {1, {10, 25, 0}}, {2, {10, 0, 30}}};
    return data;
}

CombatSnapshot position() {
    return {{79, 68}, std::vector<CombatTileSnapshot>(79 * 68),
            {{1, {1, false, 0}}, {2, {2, true, 0}}, {3, {1, true, 0.2f}}}};
}

void place(CombatSnapshot& state, int tile_id, int owner, int terrain, CombatUnitSnapshot unit) {
    auto& tile = state.tiles.at(static_cast<std::size_t>(tile_id));
    tile.active = true;
    tile.country = owner;
    tile.terrain_id = terrain;
    tile.unit = std::move(unit);
}

void expect_exchange(const CombatSnapshot& state, const CombatDefinitions& data, int from, int to,
                     std::uint64_t seed, std::uint64_t final_state, int damage, int counter) {
    BattleRandom random;
    random.restore_state(seed);
    const auto result = calculate_combat(state, data, from, to, random);
    require(result.damage_to_defender == damage && result.damage_to_attacker == counter,
            "Resolved original exchange changed damage");
    require(random.state() == final_state, "Resolved original exchange changed random consumption");
}

void original_cases() {
    const auto data = definitions();
    auto state = position();
    const CommanderSnapshot treville{2401, {0, 0, 2, 5, 2, 2, 3}, 4, {5, -1}};
    place(state, 2702, 1, 1, {0, 181, 216, 0, 1, 0, treville});
    place(state, 2623, 2, 1, {1, 47, 125, 0, 0, 0, std::nullopt});
    expect_exchange(state, data, 2702, 2623, 0x92a1a29cc1bbb05fULL, 0xe4e9d4970f3e862eULL, 61, 24);
    expect_exchange(state, data, 2702, 2623, 0xcea4cf9f2d128b23ULL, 0xdd7266fafa5aea62ULL, 78, 21);

    state = position();
    const CommanderSnapshot hood{7201, {0, 0, 3, 4, 0, 1, 2}, 2, {44, -1}};
    place(state, 3185, 2, 1, {0, 222, 244, 0, 1, 0, hood});
    place(state, 3104, 1, 0, {2, 41, 90, 0, 1, 0, std::nullopt});
    expect_exchange(state, data, 3185, 3104, 0x8fcd60ac9e1f7971ULL, 0x0267b9b22213eb38ULL, 69, 76);

    state = position();
    const CommanderSnapshot huarte{13302, {0, 0, 1, 3, 2, 0, 2}, 1, {44, -1}};
    const CommanderSnapshot claude{9401, {2, 0, 1, 0, 2, 3, 3}, 1, {45, -1}};
    place(state, 2703, 2, 1, {3, 216, 216, 0, 1, 0, huarte});
    place(state, 2783, 1, 4, {4, 151, 179, 0, 2, 0, claude});
    state.tiles[2703].construction = ConstructionSnapshot{3, 2};
    state.tiles[2783].construction = ConstructionSnapshot{0, 6};
    state.tiles[2783].vegetation = 2;
    const auto city = resolve_damage_exchange(state, data, 2703, 2783);
    require(!city.counterattack_eligible && city.attack.target_defense_reduction == 18.0f / 100.0f,
            "City defense or original range eligibility changed");
    expect_exchange(state, data, 2703, 2783, 0xa7da42ae8bdb664fULL, 0xd9b8ec5ba350db7aULL, 27, 0);

    state = position();
    place(state, 3180, 2, 9, {5, 30, 60, 0, 0, 0, std::nullopt});
    place(state, 3101, 1, 0, {6, 70, 70, 0, 0, 0, std::nullopt});
    expect_exchange(state, data, 3180, 3101, 0x56b07c4122ee7455ULL, 0xdb0ef178ba9ed30cULL, 14, 16);
}

void effects_and_boundaries() {
    auto data = definitions();
    auto state = position();
    data.commanders.emplace(900, CommanderDefinition{{13, 12, 15, 14}});
    CommanderSnapshot general{900, {2, 0, 0, 0, 0, 0, 0}, 1, {-1, -1}};
    place(state, 2702, 1, 0, {5, 1, 60, 0, 0, 0, general});
    place(state, 2703, 2, 0, {6, 70, 70, 0, 0, 0, std::nullopt});
    auto& source = *state.tiles[2702].unit;
    auto input = resolve_damage_unit(state, data, 2702);
    require(input.minimum_attack == 4 && input.maximum_attack == 6 && !input.use_full_strength_rolls,
            "Locked skills were treated as active");
    source.commander->active_skill_count = 3;
    input = resolve_damage_unit(state, data, 2702);
    require(input.maximum_attack == 7 && input.use_full_strength_rolls, "Active skills not applied");
    data.items.emplace(900, ItemDefinition{4, 0, 4});
    source.commander->active_skill_count = 0;
    source.commander->items = {900, -1};
    require(resolve_damage_unit(state, data, 2702).use_full_strength_rolls,
            "Full-strength equipment was incorrectly category-filtered");

    // Nonzero, deliberately category-mismatched aura distinguishes function 15
    // from the earlier incorrect documentation's function 13.
    data.items.emplace(901, ItemDefinition{14, 3, 4});
    data.items.emplace(902, ItemDefinition{15, 4, 4});
    data.items.emplace(903, ItemDefinition{13, 99, -1});
    general.items = {901, 902};
    place(state, 2781, 1, 0, {5, 60, 60, 0, 0, 0, general});
    general.items = {903, 902};
    place(state, 2623, 1, 0, {5, 60, 60, 0, 0, 0, general});
    input = resolve_damage_unit(state, data, 2702);
    require(input.adjacent_attack == 3 && input.adjacent_defense == 8,
            "Aura function, stacking or target filtering changed");
    state.tiles[2623].country = 3;
    input = resolve_damage_unit(state, data, 2702);
    require(input.adjacent_attack == 3 && input.adjacent_defense == 8,
            "A distinct country in the same relationship group lost its aura");
    require(tile_defense_reduction(state, data, 2623, ArmyCategory::infantry, false) == 0.2f
            && tile_defense_reduction(state, data, 2702, ArmyCategory::infantry, false) == 0.0f,
            "Allied countries shared authoritative AI defense state");
    state.tiles[2623].country = 2;
    state.tiles[2781].active = false;
    input = resolve_damage_unit(state, data, 2702);
    require(input.adjacent_attack == 0 && input.adjacent_defense == 0, "Enemy/inactive aura leaked");

    state.tiles[2702].terrain_id = 1;
    source.commander->items = {-1, -1};
    require(resolve_damage_exchange(state, data, 2702, 2703).attack.multiplier == 0.8f,
            "Embarked ground-unit penalty missing");
    data.items.emplace(904, ItemDefinition{12, 0, 4});
    source.commander->items = {904, -1};
    require(resolve_damage_exchange(state, data, 2702, 2703).attack.multiplier == 1.0f,
            "Equipment function 12 did not remove sea penalty");

    auto& target = state.tiles[2703];
    target.vegetation = 2;
    target.installation = 1;
    state.countries[2].defense_bonus = 0.1f;
    require(tile_defense_reduction(state, data, 2703, ArmyCategory::cavalry, false) == 0.25f + 0.1f,
            "Installation must take maximum with terrain, then add AI bonus");
    target.construction = ConstructionSnapshot{0, 2};
    require(tile_defense_reduction(state, data, 2703, ArmyCategory::cavalry, false) == 0.06f + 0.1f,
            "Building did not replace vegetation and installation defense");
    require(tile_defense_reduction(state, data, 2703, ArmyCategory::cavalry, true) == 0.1f,
            "Ignoring construction incorrectly removed AI bonus");
    source.commander->active_skill_count = 4;
    require(resolve_damage_exchange(state, data, 2702, 2703).attack.target_defense_reduction == 0,
            "Infantry terrain immunity did not bypass the whole reduction lookup");

    target.unit->morale = -3;
    require(!resolve_damage_exchange(state, data, 2702, 2703).counterattack_eligible, "Broken morale countered");
    target.unit->morale = -2;
    require(resolve_damage_exchange(state, data, 2702, 2703).counterattack_eligible, "Morale -2 was treated as -3");
    target.unit->definition_index = 2;
    target.unit->fort_cooldown = 1;
    require(!resolve_damage_exchange(state, data, 2702, 2703).counterattack_eligible, "Cooling fort countered");
    target.unit->fort_cooldown = 0;
    require(resolve_damage_exchange(state, data, 2702, 2703).counterattack_eligible, "Ready fort could not counter");
    data.armies[2].type = 13;
    require(!resolve_damage_exchange(state, data, 2702, 2703).counterattack_eligible, "Rocket defender countered");

    state = position();
    place(state, 2702, 1, 0, {5, 60, 60, 0, 0, 0, std::nullopt});
    place(state, 2703, 2, 0, {7, 100, 100, 0, 0, 0, std::nullopt});
    state.tiles[2702].construction = ConstructionSnapshot{0, 1};
    state.tiles[2703].construction = ConstructionSnapshot{4, 1};
    require(resolve_damage_exchange(state, data, 2702, 2703).counterattack.multiplier == 0.95f,
            "Static siege-counter source-building asymmetry was normalized away");
    state.tiles[2702].construction = ConstructionSnapshot{4, 1};
    state.tiles[2703].construction = ConstructionSnapshot{0, 1};
    require(resolve_damage_exchange(state, data, 2702, 2703).counterattack.multiplier == 0.95f * 1.4f,
            "Static siege-counter source-building lookup changed");

    BattleRandom random(83);
    const auto saved_random = random.state();
    state.tiles[2702].unit->commander = general;
    state.tiles[2702].unit->commander->items = {99999, -1};
    bool rejected = false;
    try { (void)calculate_combat(state, data, 2702, 2703, random); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && random.state() == saved_random, "Unknown item became zero or changed RNG");
}

void counterattack_previews() {
    auto data = definitions();
    auto state = position();
    place(state, 2702, 1, 0, {0, 181, 216, 0, 0, 0, std::nullopt});
    place(state, 2703, 2, 0, {1, 1, 125, 0, 0, 0, std::nullopt});
    const auto check = [&](CounterattackStatus reason) {
        const auto original_tiles = state.tiles;
        BattleRandom skipped_preview(83);
        const auto skipped = calculate_combat(state, data, 2702, 2703, skipped_preview);
        for (int i = 0; i < 3; ++i)
            require(counterattack_status(state, data, 2702, 2703) == reason, "Wrong counterattack explanation");
        BattleRandom after_preview(83);
        const auto result = calculate_combat(state, data, 2702, 2703, after_preview);
        require((result.counterattack_rolls.count > 0) == (reason == CounterattackStatus::available),
                "Preview and settled counterattack disagree");
        require(after_preview.state() == skipped_preview.state() && result.damage_to_defender == skipped.damage_to_defender
                && result.damage_to_attacker == skipped.damage_to_attacker && state.tiles == original_tiles,
                "Reading a preview changed the position, combat damage or random state");
    };
    check(CounterattackStatus::available);
    data.armies[1].minimum_range = 2;
    data.armies[1].maximum_range = 2;
    check(CounterattackStatus::out_of_range);
    data.armies[1].minimum_range = 1;
    state.tiles[2703].unit->morale = -3;
    check(CounterattackStatus::broken_morale);
    state.tiles[2703].unit->morale = 0;
    state.tiles[2703].unit->definition_index = 2;
    state.tiles[2703].unit->fort_cooldown = 1;
    check(CounterattackStatus::fort_cooling);
    data.armies[2].type = 13;
    check(CounterattackStatus::rocket_exchange);
    state.tiles[2703].unit->definition_index = 1;
    data.armies[0].type = 13;
    check(CounterattackStatus::rocket_exchange);
}

void geometry() {
    const HexGrid map{79, 68};
    require(map.neighbors(0) == std::array<int, 6>{1, 79, -1, -1, -1, -1}, "Original corner neighbors changed");
    require(map.neighbors(79) == std::array<int, 6>{80, 159, 158, -1, 0, 1}, "Original odd-row neighbors changed");
    require(map.distance(2703, 2783) == 2 && map.distance(2783, 2703) == 2,
            "Original city attack distance changed");
    const HexGrid single{1, 1};
    require(single.neighbors(0) == std::array<int, 6>{-1, -1, -1, -1, -1, -1}, "Single tile wrapped around");
    bool rejected = false;
    try { (void)map.neighbors(map.tile_count()); }
    catch (const std::out_of_range&) { rejected = true; }
    require(rejected, "Off-map tile accepted");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc > 3) throw std::invalid_argument("Usage: combat-inputs-test [private-query-fixture [combat-catalog]]");
        original_cases();
        effects_and_boundaries();
        counterattack_previews();
        geometry();
        if (argc >= 2) verify_query_fixture(argv[1], argc == 3 ? argv[2] : nullptr);
        std::cout << "PASS: definition-to-damage exchanges, active effects, defenses, counter eligibility and geometry\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
