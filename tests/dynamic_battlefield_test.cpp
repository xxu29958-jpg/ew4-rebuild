#include "persistence/game_save.hpp"
#include "rules/attack_action.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/morale.hpp"
#include "rules/movement.hpp"
#include "rules/movement_action.hpp"
#include "rules/territory.hpp"
#include "rules/unit_turn.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace ew4::rules;
using namespace ew4::persistence;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

CombatDefinitions make_defs() {
    CombatDefinitions d;
    // 0: line infantry, 1: sapper/engineer infantry (type 5), 2: field artillery (type 10), 3: siege artillery (type 11)
    d.armies = {
        {0, ArmyCategory::infantry, 0, 20, 20, 0, 1, 1, 100, 4, 2},
        {5, ArmyCategory::infantry, 0, 22, 22, 0, 1, 1, 100, 4, 2},
        {10, ArmyCategory::artillery, 0, 60, 60, 2, 1, 2, 100, 2, 4},
        {11, ArmyCategory::artillery, 1, 80, 80, 2, 1, 2, 100, 2, 4},
    };
    auto& fra_set = d.army_sets["fra"];
    fra_set[{0, 0}] = {0};
    fra_set[{5, 0}] = {1};
    fra_set[{10, 0}] = {2};
    fra_set[{11, 1}] = {3};
    d.army_sets["others"] = fra_set;

    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.installation_penalties[0] = {12, 12, 25}; // trench
    d.installation_penalties[1] = {15, 15, 10}; // palisade
    d.installation_penalties[2] = {12, 12, 25}; // bunker

    d.construction_avoid[0] = {10, 15, 20, 25, 30, 35};
    d.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    d.construction_income[0] = {{20, 5, 0}, {30, 8, 0}, {40, 10, 0}, {50, 15, 0}};
    d.construction_recruits[0] = {
        {{0, 0}}, {{0, 0}}, {{0, 0}}, {{0, 0}},
    };
    d.construction_maximum_level[0] = 6;

    d.cards[0] = {CardKind::recruit, 0, 0, 20, 0, 0};
    d.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    d.cards[43] = {CardKind::installation, -1, 0, 35, 15, 0};
    d.cards[44] = {CardKind::special, -1, 0, 65, 0, 0};
    return d;
}

runtime::GameState make_board(const CombatDefinitions& defs) {
    (void)defs;
    runtime::GameState s;
    s.content_id = "v25-test";
    s.position.grid = {6, 4}; // 24 tiles
    s.position.tiles.resize(24);
    for (int i = 0; i < 24; ++i) {
        auto& t = s.position.tiles[i];
        t.active = true;
        t.terrain_id = 0;
        t.movement_cost = 2;
        t.country = (i % 6 < 3) ? 0 : 1;
        s.position.countries[*t.country].territory_order.push_back(i);
    }
    s.position.countries[0].relationship_group = 1;
    s.position.countries[0].ai_controlled = false;
    s.position.countries[0].name = "fra";
    s.position.countries[0].army_country_name = "fra";
    s.position.countries[0].army_technology.fill(0);
    s.position.countries[0].resources = {500, 300, 1000};

    s.position.countries[1].relationship_group = 2;
    s.position.countries[1].ai_controlled = true;
    s.position.countries[1].name = "aus";
    s.position.countries[1].army_country_name = "fra";
    s.position.countries[1].army_technology.fill(0);
    s.position.countries[1].resources = {500, 300, 1000};

    s.position.city_industry = true;
    s.position.player_sector = 0;
    s.position.geographic_sectors.assign(24, 0);
    s.position.countries[0].sector_budgets[0] = {500, 300, 0};
    s.position.countries[1].sector_budgets[0] = {500, 300, 0};

    // Place level 3 city at tile 7 (country 0) and level 3 city at tile 10 (country 1)
    s.position.tiles[7].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    s.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};

    s.battle.game_mode = 2;
    s.battle.round = 2;
    s.battle.round_limit = 30;
    s.battle.victory_mode = 0;
    s.battle.command_centers = {7, 10};
    s.turn.current_country = 0;
    s.bounds = {0, 0, 6, 4};
    return s;
}

CombatUnitSnapshot make_unit(CombatSnapshot& board, std::size_t def_idx, int str) {
    CombatUnitSnapshot u{def_idx, str, 100, 0, 0, 0, {}};
    u.identity = allocate_unit_identity(board);
    u.command_sector = 0;
    u.movement = 4;
    return u;
}

void test_city_dynamics_and_decoupling(const CombatDefinitions& defs) {
    auto s = make_board(defs);
    initialize_dynamic_battlefield(s.position, defs);
    check(s.position.dynamic_battlefield, "Dynamic battlefield flag not initialized");
    const auto& city7 = *s.position.tiles[7].construction;
    check(city7.population == 120 + 3 * 95, "Expected initial city pop 405");
    check(city7.prosperity == 50 && city7.durability == 100, "Expected standard intact opening city");
    check(tile_income(s.position.tiles[7], defs, true).money == 40, "Expected 1000 permille neutral income");

    // Test recruitment manpower consumption & muster scar bit
    const int pop_before = s.position.tiles[7].construction->population;
    check(can_play_card(s.position, defs, 0, 0, 7), "Should recruit in healthy city");
    const auto rec = execute_card_purchase(s.position, defs, 0, 0, 7);
    check(rec.purchased && s.position.tiles[7].construction->population == pop_before - 35,
          "Infantry recruit did not debit 35 manpower");
    check((s.position.tiles[7].battlefield_scars & 0x04) != 0, "Expected fresh_muster scar bit");

    // Invariant A09-3: Prosperity drop does NOT collapse physical building durability
    s.position.tiles[7].construction->prosperity = 10;
    change_territory_owner(s.position, 8, 1);
    s.position.tiles[8].unit = make_unit(s.position, 0, 100);
    advance_city_turn(s.position, defs, 0, 3);
    check(s.position.tiles[7].construction->prosperity < 10, "Expected siege to lower prosperity");
    check(s.position.tiles[7].construction->durability == 100,
          "A09 failure: prosperity drop damaged physical durability");
    check((s.position.tiles[7].battlefield_scars & 0x04) == 0, "Muster flag should clear on owner turn start");

    // Invariant A09-1: Garrison wipeout inside intact city != building auto-destruction
    auto s2 = make_board(defs);
    initialize_dynamic_battlefield(s2.position, defs);
    // Row 1: col 2 is tile 8 (country 0), col 3 is tile 9 (country 1). Put country 1 city at tile 9 with 5 HP garrison!
    s2.position.tiles[9].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    s2.position.tiles[9].construction->population = 320;
    s2.position.tiles[9].construction->prosperity = 60;
    s2.position.tiles[9].construction->durability = 90;
    s2.position.tiles[9].unit = make_unit(s2.position, 0, 5);
    s2.position.tiles[8].unit = make_unit(s2.position, 0, 100); // c0 infantry

    BattleRandom br(123);
    PlatformRandom pr(456);
    const auto atk = execute_attack(s2.position, defs, {0, 8, 9, false}, s2.battle, s2.headquarters, br, pr);
    check(atk.status == AttackStatus::applied && !s2.position.tiles[9].unit.has_value(),
          "Expected garrison wipeout at tile 9");
    check(s2.position.tiles[9].construction.has_value() && s2.position.tiles[9].construction->durability >= 78,
          "A09 failure: garrison wipeout auto-destroyed the city");

    // Invariant A09-2: City capture preserves durability & applies bounded prosperity/population shock
    // First set city 9 into damaged state (durability = 48), refresh attacker movement, then capture
    s2.position.tiles[9].construction->durability = 48;
    s2.position.tiles[8].unit->movement = 4;
    const int pros_before_cap = s2.position.tiles[9].construction->prosperity;
    const int pop_before_cap = s2.position.tiles[9].construction->population;
    const auto mov = execute_movement(s2.position, defs, 0, 8, 9, s2.battle, br, pr, false);
    check(mov.status == MovementStatus::applied && s2.position.tiles[9].country == 0, "Expected capture of tile 9");
    check(s2.position.tiles[9].construction->durability == 48,
          "A09 failure: capturing city reset or altered structural durability");
    check(s2.position.tiles[9].construction->prosperity == pros_before_cap - 8,
          "Expected -8 capture prosperity shock");
    check(s2.position.tiles[9].construction->population < pop_before_cap, "Expected population shock on capture");

    // Damaged supply & income scaling, plus Ruined lockout
    check(tile_income(s2.position.tiles[9], defs, true).money < 40, "Expected damaged income reduction");
    check(construction_supply(s2.position.tiles[9], defs) < 20, "Expected damaged supply reduction");
    s2.position.tiles[9].construction->durability = 20;
    check(tile_income(s2.position.tiles[9], defs, true).money == 0, "Expected ruined city 0 income");
    check(construction_supply(s2.position.tiles[9], defs) == 0, "Expected ruined city 0 supply");
    check(!can_play_card(s2.position, defs, 0, 0, 9), "Ruined city must forbid recruitment");
    check(!can_play_card(s2.position, defs, 0, 44, 9), "Ruined city must forbid upgrade");

    // Invariant A09-4: Repair increases durability (+35 -> 55), leaves prosperity & population unchanged
    s2.position.tiles[9].unit.reset();
    const int repair_pros = s2.position.tiles[9].construction->prosperity;
    const int repair_pop = s2.position.tiles[9].construction->population;
    check(can_repair_construction(s2.position, 0, 9), "Expected affordable repair");
    check(execute_repair_construction(s2.position, 0, 9), "Repair failed");
    check(s2.position.tiles[9].construction->durability == 55, "Expected +35 durability repair");
    check(s2.position.tiles[9].construction->prosperity == repair_pros &&
              s2.position.tiles[9].construction->population == repair_pop,
          "A09 failure: repair modified prosperity or population");
}

void test_trench_mechanics_and_save_v25(const CombatDefinitions& defs) {
    auto s = make_board(defs);
    initialize_dynamic_battlefield(s.position, defs);

    // Build 3 connected trenches on country 0 tiles: row1 col1=7? No, 7 has city! Pick tiles 1 (0,1), 2 (0,2), 8 (1,2).
    // Grid width=6, odd_r: tile 2=(col 2, row 0) neighbors include tile 1 (W) and tile 8 (SE) -> 2 friendly neighbors!
    for (int tid : {1, 2, 8}) {
        s.position.tiles[tid].installation = 0; // trench
        s.position.tiles[tid].installation_durability = 100;
    }
    const std::uint8_t mask2 = compute_trench_bitmask(s.position, 2);
    check((mask2 & (1u << 3)) != 0, "Expected W neighbor tile 1 in trench bitmask");
    check(is_connected_trench_line(s.position, 2), "Expected tile 2 with >=2 adjacent trenches to form connected line");

    // Ranged defense >= 0.30 (0.25 + 0.05 connected bonus)
    const float ranged_def = tile_defense_reduction(s.position, defs, 2, ArmyCategory::artillery, false);
    check(std::abs(ranged_def - 0.30f) < 0.01f, "Expected 30% connected trench ranged defense reduction");

    s.position.tiles[2].unit = make_unit(s.position, 0, 100);
    s.position.tiles[2].unit.reset();
    s.position.tiles[14].installation = 0;
    s.position.tiles[14].installation_durability = 100;
    s.position.tiles[8].unit = make_unit(s.position, 0, 100);
    s.position.tiles[9].unit = make_unit(s.position, 0, 100);
    s.position.tiles[7].construction.reset();
    change_territory_owner(s.position, 7, 1);
    s.position.tiles[7].unit = make_unit(s.position, 0, 100);
    check(has_opposed_enemies(s.position, 8), "Expected geometric opposed enemies across 7 and 9");
    check(is_connected_trench_line(s.position, 8), "Expected connected trench line at 8");
    update_neighbor_morale(s.position, defs, 8);
    check(s.position.tiles[8].unit->morale_situation == 0,
          "A10 failure: connected trench line did not prevent flank penalty");

    // Hostile movement impedance (+3) entering intact trench at tile 14
    s.position.tiles[14].unit.reset();
    check(movement_entry_cost(s.position, defs, 14, 0, ArmyCategory::infantry, false, false, {1}) == 5,
          "Expected 2 base + 3 trench movement penalty for hostile unit");

    // Artillery / sapper bombardment degrades trench durability -> ruined (bonus disabled) -> crater at 0
    s.position.tiles[14].unit = make_unit(s.position, 0, 100);
    CombatUnitSnapshot sapper{1, 100, 100, 0, 0, 0, {}}; // type 5
    apply_fortification_combat_wear(s.position.tiles[14], &sapper, defs, 30);
    check(s.position.tiles[14].installation_durability == 60, "Expected -40 sapper damage -> 60%");
    const float damaged_def = tile_defense_reduction(s.position, defs, 14, ArmyCategory::artillery, false);
    check(damaged_def > 0.10f && damaged_def < 0.20f, "Expected halved damaged trench defense");
    apply_fortification_combat_wear(s.position.tiles[14], &sapper, defs, 30); // -> 20% (ruined!)
    check(s.position.tiles[14].installation.has_value() && s.position.tiles[14].installation_durability == 20,
          "Expected ruined trench visual state in 1..29%");
    check(tile_defense_reduction(s.position, defs, 14, ArmyCategory::artillery, false) == 0.0f,
          "Ruined trench must provide 0 military defense reduction");
    apply_fortification_combat_wear(s.position.tiles[14], &sapper, defs, 30); // -> 0 -> reset & crater scars
    check(!s.position.tiles[14].installation.has_value() && (s.position.tiles[14].battlefield_scars & 0x03) == 0x03,
          "Expected destroyed trench to leave crater + scorch scars");

    // Save v25 game & v30 career roundtrip
    change_territory_owner(s.position, 7, 0); // Restore clean ownership consistency before encode check
    s.position.tiles[7].construction = ConstructionSnapshot{0, 2, -1, false, 0, 222, 61, 74};
    s.position.tiles[8].battlefield_scars = 0x05;
    s.position.tiles[8].installation_durability = 58;
    const auto game_bytes = encode_game_save(s, 3, defs);
    const auto game_back = decode_game_save(game_bytes, s.content_id, defs);
    check(game_back.format_version == persistence::current_game_format && game_back.state == s,
          "current game save roundtrip mismatch");

    auto career = runtime::new_career(s.content_id, "profile-v25");
    runtime::start_career_battle(career, s, "world1805-theater.btl-1");
    const auto car_bytes = encode_career_save(career, 2, defs);
    const auto car_back = decode_career_save(car_bytes, career.content_id, career.profile_content_id, defs);
    check(car_back.format_version == persistence::current_career_format && car_back.state == career,
          "current career save roundtrip mismatch");
}

} // namespace

int main() {
    try {
        const auto defs = make_defs();
        test_city_dynamics_and_decoupling(defs);
        test_trench_mechanics_and_save_v25(defs);
        std::cout << "dynamic-battlefield tests passed (A08, A09 invariants 1-4, A10, v25/v30 save roundtrip)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
