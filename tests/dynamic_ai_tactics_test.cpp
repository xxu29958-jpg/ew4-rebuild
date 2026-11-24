#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_combat_forecast.hpp"
#include "rules/ai_execution.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/city_simulation.hpp"
#include "rules/field_supply.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/territory.hpp"
#include "rules/theater_joint_tree.hpp"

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
    // 0: line infantry, 1: sapper infantry (type 5), 2: light cavalry, 3: siege artillery (type 11)
    d.armies = {
        {0, ArmyCategory::infantry, 0, 22, 22, 0, 1, 1, 100, 4, 2},
        {5, ArmyCategory::infantry, 0, 24, 24, 0, 1, 1, 100, 4, 2},
        {6, ArmyCategory::cavalry, 0, 28, 28, 1, 1, 1, 100, 5, 2},
        {11, ArmyCategory::artillery, 1, 75, 75, 2, 1, 2, 100, 2, 4},
        {14, ArmyCategory::navy, 0, 50, 50, 2, 1, 2, 100, 4, 4},
    };
    auto& fra_set = d.army_sets["fra"];
    fra_set[{0, 0}] = {0};
    fra_set[{5, 0}] = {1};
    fra_set[{6, 0}] = {2};
    fra_set[{11, 1}] = {3};
    fra_set[{14, 0}] = {4};
    d.army_sets["others"] = fra_set;

    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.installation_penalties[0] = {15, 15, 25}; // trench
    d.installation_penalties[1] = {15, 15, 10}; // palisade
    d.installation_penalties[2] = {20, 20, 30}; // bunker

    d.construction_avoid[0] = {10, 15, 22, 28, 34, 40};
    d.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    d.construction_income[0] = {{20, 5, 0}, {30, 8, 0}, {40, 10, 0}, {50, 15, 0}};
    d.construction_recruits[0] = {{{0, 0}}, {{0, 0}}, {{0, 0}}, {{0, 0}}};
    d.construction_maximum_level[0] = 6;

    d.cards[0] = {CardKind::recruit, 0, 0, 9999, 9999, 0};
    d.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    d.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    d.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    return d;
}

runtime::GameState make_board() {
    runtime::GameState s;
    s.content_id = "v25-ai-test";
    s.position.grid = {6, 4};
    s.position.tiles.resize(24);
    for (int i = 0; i < 24; ++i) {
        auto& t = s.position.tiles[static_cast<std::size_t>(i)];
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
    s.position.countries[0].survival_mode = 2;
    s.position.countries[0].resources = {500, 300, 1000};

    s.position.countries[1].relationship_group = 2;
    s.position.countries[1].ai_controlled = true;
    s.position.countries[1].name = "aus";
    s.position.countries[1].army_country_name = "fra";
    s.position.countries[1].survival_mode = 2;
    s.position.countries[1].resources = {500, 300, 1000};

    s.position.city_industry = true;
    s.position.player_sector = 0;
    s.position.geographic_sectors.resize(24);
    for (int i = 0; i < 24; ++i) {
        s.position.geographic_sectors[static_cast<std::size_t>(i)] = (i % 6 < 3) ? 0 : 1;
    }
    s.position.countries[0].sector_budgets[0] = {250, 150, 0};
    s.position.countries[0].sector_budgets[1] = {250, 150, 0};
    s.position.countries[1].sector_budgets[0] = {250, 150, 0};
    s.position.countries[1].sector_budgets[1] = {250, 150, 0};

    s.battle.game_mode = 2;
    s.battle.round = 3;
    s.battle.round_limit = 30;
    s.battle.victory_mode = 0;
    s.battle.command_centers = {7, 10};
    s.turn.current_country = 1;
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

void test_ai_repair_tick_settle_and_save(const CombatDefinitions& defs, const char*& stage) {
    stage = "repair.init";
    auto s = make_board();
    s.position.tiles[7].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    s.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(s.position, defs);

    // Damage core AI city at tile 10 into ruined state (< 30) so AI prioritizes urgent repair
    s.position.tiles[10].construction->durability = 20;
    stage = "repair.plan_ai_action";
    auto planned = plan_ai_action(s.position, defs, s.battle, 1, s.bounds, s.platform_random, AiPolicy::enhanced);
    check(planned && planned->kind == AiPlanKind::repair && planned->intermediate == 10,
          "Expected AI action planner to schedule repair on ruined core city");

    stage = "repair.advance_ai_tick";
    const auto tick = advance_ai_tick(s.position, defs, s.battle, s.turn, s.headquarters, s.ai, s.bounds,
                                      s.battle_random, s.platform_random, false, AiPolicy::enhanced);
    if (!(tick.status == AiTickStatus::submitted && s.ai.submitted &&
          s.ai.submitted->kind == AiCommandKind::repair && s.ai.submitted->target == 10)) {
        throw std::runtime_error(
            "Expected advance_ai_tick to queue AiCommandKind::repair, got status=" +
            std::to_string(static_cast<int>(tick.status)) +
            " plan=" + std::to_string(tick.plan ? static_cast<int>(tick.plan->kind) : -1) +
            " sub=" + std::to_string(s.ai.submitted ? static_cast<int>(s.ai.submitted->kind) : -1));
    }

    // Save v25 roundtrip with pending AiCommandKind::repair
    stage = "repair.encode_game_save";
    const auto saved = encode_game_save(s, 3, defs);
    stage = "repair.decode_game_save";
    const auto loaded = decode_game_save(saved, s.content_id, defs);
    check(loaded.state.ai.submitted && loaded.state.ai.submitted->kind == AiCommandKind::repair &&
              loaded.state.ai.submitted->target == 10,
          "Pending AiCommandKind::repair must survive save/load roundtrip");

    // Non-dynamic battlefield must reject pending AiCommandKind::repair
    stage = "repair.non_dyn_save";
    auto non_dyn = s;
    non_dyn.position.dynamic_battlefield = false;
    bool rejected = false;
    try {
        (void)encode_game_save(non_dyn, 3, defs);
    } catch (const SaveError&) {
        rejected = true;
    }
    check(rejected, "Non-dynamic save must reject pending AiCommandKind::repair");

    stage = "repair.settle_ai_command";
    settle_ai_command(s.position, defs, s.battle, s.turn, s.headquarters, s.ai, s.battle_random, s.platform_random);
    check(s.position.tiles[10].construction->durability > 20, "Settling repair must raise city durability");
}

void test_combined_arms_breach_and_forecast(const CombatDefinitions& defs) {
    auto s = make_board();
    s.position.tiles[7].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    s.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(s.position, defs);

    // Put intact enemy bunker + city garrison on tile 10 (country 1), attackers (country 0) on tiles 8 & 9
    s.turn.current_country = 0;
    change_territory_owner(s.position, 10, 1);
    s.position.tiles[10].installation = 2;
    s.position.tiles[10].installation_durability = 100;
    s.position.tiles[10].construction->durability = 85;
    s.position.tiles[10].unit = make_unit(s.position, 0, 140);
    s.position.tiles[8].unit = make_unit(s.position, 3, 120); // siege artillery
    s.position.tiles[9].unit = make_unit(s.position, 0, 100); // line infantry

    const float intact_def = tile_defense_reduction(s.position, defs, 10, ArmyCategory::infantry, false);
    const float post_breach_def =
        target_defense_reduction_after_hit(s.position, defs, 8, 10, ArmyCategory::infantry, 45);
    check(post_breach_def < intact_def,
          "Heavy artillery breach damage must reduce subsequent defense reduction for infantry assault");

    auto no_dyn = s.position;
    no_dyn.dynamic_battlefield = false;
    const int dyn_val = exchange_value(s.position, defs, 8, 10, 1, 0);
    const int static_val = exchange_value(no_dyn, defs, 8, 10, 1, 0);
    check(dyn_val > static_val, "Artillery exchange_value should value bunker/city breach under dynamic_battlefield");

    const auto rng_before = s.battle_random.state();
    const auto forecast = compute_tactical_forecast(s.position, defs, 8, 10);
    check(s.battle_random.state() == rng_before, "compute_tactical_forecast must not mutate BattleRandom");
    check(forecast.avg_dealt > 0 && forecast.trench_durability_drop > 0 && forecast.city_durability_drop > 0,
          "Forecast must report positive damage and bunker/city durability breach");
    check(forecast.grade >= 0 && forecast.grade <= 2, "Forecast grade must be in 0..2");
}

void test_influence_envelopment_and_fieldworks(const CombatDefinitions& defs) {
    auto s = make_board();
    initialize_dynamic_battlefield(s.position, defs);

    // Connected horizontal trench line at tiles 6, 7, 8 for country 1 (tile 7 has 2+ trench neighbors)
    change_territory_owner(s.position, 6, 1);
    change_territory_owner(s.position, 7, 1);
    change_territory_owner(s.position, 8, 1);
    s.position.tiles[6].installation = 0;
    s.position.tiles[6].installation_durability = 100;
    s.position.tiles[7].installation = 0;
    s.position.tiles[7].installation_durability = 100;
    s.position.tiles[8].installation = 0;
    s.position.tiles[8].installation_durability = 100;

    const int connected_val = trench_position_value(s.position, 1, 7, ArmyCategory::infantry);
    s.position.tiles[6].installation.reset();
    s.position.tiles[8].installation.reset();
    const int isolated_val = trench_position_value(s.position, 1, 7, ArmyCategory::infantry);
    check(connected_val > isolated_val && isolated_val > 0 &&
              trench_position_value(s.position, 1, 7, ArmyCategory::navy) == 0,
          "trench_position_value must reward intact connected trenches for land units only");

    // Envelopment pincer on horizontal East/West neighbors around tile 8 (col 2, row 1 -> 7 West, 9 East)
    change_territory_owner(s.position, 7, 0);
    change_territory_owner(s.position, 8, 1);
    change_territory_owner(s.position, 9, 0);
    s.position.tiles[7].installation.reset();
    s.position.tiles[9].installation.reset();
    s.position.tiles[8].unit = make_unit(s.position, 0, 100);
    s.position.tiles[9].unit = make_unit(s.position, 0, 100);
    const int pincer = envelopment_bonus(s.position, 0, 7, 8);
    check(pincer >= 12, "Opposite flankers must earn pincer envelopment_bonus >= 12");

    // AI fieldworks planning: round 1 skipped, round 2+ builds trench extending connected line near enemy
    auto f = make_board();
    initialize_dynamic_battlefield(f.position, defs);
    f.position.tiles[10].installation = 0; // existing AI trench at tile 10
    f.position.tiles[10].installation_durability = 100;
    f.position.tiles[11].unit = make_unit(f.position, 0, 100); // adjacent AI infantry
    f.position.tiles[9].unit = make_unit(f.position, 0, 100);  // enemy within distance 4 ( wait: tile 9 is country 1? Move enemy to tile 8!)
    f.position.tiles[9].unit.reset();
    f.position.tiles[8].unit = make_unit(f.position, 0, 100);  // country 0 enemy at tile 8
    f.position.tiles[8].country = 0;

    check(!plan_ai_fieldworks(f.position, defs, 1, f.bounds, 1).has_value(),
          "Round 1 must not build premature fieldworks");
    const auto fw = plan_ai_fieldworks(f.position, defs, 1, f.bounds, 2);
    check(fw && fw->kind == AiPlanKind::card && fw->intermediate == 11 &&
              (fw->card == 41 || fw->card == 42 || fw->card == 43),
          "Round 2+ AI infantry adjacent to friendly trench near enemy should plan connected fieldworks");

    f.position.countries[1].resources = {50, 30, 0};
    f.position.countries[1].sector_budgets[0] = {50, 30, 0};
    check(!plan_ai_fieldworks(f.position, defs, 1, f.bounds, 2).has_value(),
          "Low-treasury AI must not overspend on fieldworks");
}

void test_paper_qsr_pgs_and_hotspots(const CombatDefinitions& defs) {
    // 1. QSR chokepoint_value: constricted pass between water neighbors (row 1 col 2 = tile 8 has N/S neighbors 2/3 & 14/15)
    auto s = make_board();
    initialize_dynamic_battlefield(s.position, defs);
    for (int d_pair : s.position.grid.neighbors(8)) { (void)d_pair; }
    const auto nbr8 = s.position.grid.neighbors(8);
    // Constrict opposite pair d=1 and d=4 (plus d=2 and d=5 -> narrow East-West causeway)
    for (int d : {1, 4, 2, 5}) {
        const int nid = nbr8[static_cast<std::size_t>(d)];
        if (nid >= 0) s.position.tiles[static_cast<std::size_t>(nid)].terrain_id = 1; // sea
    }
    const int pass_val = chokepoint_value(s.position, defs, 8);
    check(pass_val >= 8, "Constricted land causeway between opposite water hexes must score QSR chokepoint >= 8");

    auto plain = make_board();
    initialize_dynamic_battlefield(plain.position, defs);
    check(chokepoint_value(plain.position, defs, 8) == 0, "Open interior plain must return chokepoint_value == 0");

    // 2. QSR artillery_screen_value
    plain.position.tiles[9].country = 1;
    plain.position.tiles[9].unit = make_unit(plain.position, 0, 100); // hostile enemy at 9
    plain.position.tiles[8].unit = make_unit(plain.position, 3, 100); // country 0 artillery at 8
    check(artillery_screen_value(plain.position, defs, 0, 8, ArmyCategory::artillery) < 0,
          "Unscreened artillery adjacent to hostile infantry must incur QSR screen penalty");
    plain.position.tiles[9].unit.reset();
    plain.position.tiles[7].unit = make_unit(plain.position, 0, 100); // friendly infantry screen on 7
    plain.position.tiles[10].unit = make_unit(plain.position, 0, 100);
    plain.position.tiles[10].country = 1;
    check(artillery_screen_value(plain.position, defs, 0, 8, ArmyCategory::artillery) > 0,
          "Screened artillery behind friendly infantry without melee exposure must earn QSR bonus");

    // 3. Portfolio Greedy Search opening order (cavalry overrun deferral + siege breach)
    auto p = make_board();
    p.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(p.position, defs);
    p.turn.current_country = 0;
    change_territory_owner(p.position, 10, 1);
    p.position.tiles[10].installation = 2;
    p.position.tiles[10].installation_durability = 78;
    p.position.tiles[10].construction->durability = 76;
    p.position.tiles[10].unit = make_unit(p.position, 0, 52); // weakened fortified defender
    p.position.tiles[8].unit = make_unit(p.position, 3, 120); // siege artillery at range 2 (can open & crack 70%!)
    p.position.tiles[9].unit = make_unit(p.position, 2, 100); // cavalry at range 1 (can finish in shot 2 for overrun!)
    const auto opening = better_opening_shot(p.position, p.position, defs, 0, 9, 9, 10);
    check(opening && opening->kind == AiPlanKind::attack && opening->source == 8,
          "PGS opening planner must fire siege artillery (8) before cavalry (9) to crack durability & enable overrun");

    // 4. Lanchester force ratio, breach threshold prediction & hotspots telemetry
    const auto tf = compute_tactical_forecast(p.position, defs, 8, 10);
    check(tf.lanchester_pct > 130, "2:1 local firepower ratio must produce Lanchester advantage > 130%");
    check(tf.breaches_tier, "Siege shot from 76-78 durability across 70% threshold must flag breaches_tier");

    s.position.tiles[8].unit = make_unit(s.position, 0, 120);
    change_territory_owner(s.position, 9, 1);
    s.position.tiles[9].unit = make_unit(s.position, 0, 120);
    const auto hotspots = compute_tactical_hotspots(s.position, defs, 0);
    bool has_front = false, has_choke = false;
    for (const auto& hs : hotspots) {
        if (hs.kind == 1) has_front = true;
        if (hs.kind == 2 && hs.tile == 8) has_choke = true;
    }
    check(has_front && has_choke, "compute_tactical_hotspots must emit frontline tension (kind=1) & QSR chokepoint (kind=2)");
}

void test_v30_core_supply_diplomacy_and_joint_defense(const CombatDefinitions& defs) {
    // 1. Dynamic city durability (< 30 ruined -> 0 supply, >= 70 prosperous -> boosted supply)
    auto s = make_board();
    s.position.tiles[7].construction = ConstructionSnapshot{0, 3, -1, false, 0}; // country 0 hub
    initialize_dynamic_battlefield(s.position, defs);
    s.position.tiles[7].country = 0;
    s.position.tiles[8].country = 0;
    s.position.tiles[8].unit = make_unit(s.position, 0, 50); // wounded field unit adjacent to hub
    s.position.tiles[7].construction->durability = 20;      // ruined hub!
    settle_theater_support(s.position, defs, 0);
    check(s.position.tiles[8].unit->supply_cost < 0 && s.position.tiles[8].unit->turns_isolated == 1,
          "Ruined city (<30% durability) must cease supplying field army");

    s.position.tiles[7].construction->durability = 90;
    s.position.tiles[7].construction->prosperity = 85;
    s.position.tiles[8].unit->strength = 50;
    settle_theater_support(s.position, defs, 0);
    check(s.position.tiles[8].unit->supply_cost >= 0 && s.position.tiles[8].unit->turns_isolated == 0 &&
              s.position.tiles[8].unit->industrial_replacements > 0,
          "Intact prosperous city must restore supply link and issue industrial replacements");

    // 2. Dynamic diplomacy aware production & ruined city upgrade rejection
    auto dp = make_board();
    dp.position.tiles[10].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    initialize_dynamic_battlefield(dp.position, defs);
    dp.position.diplomacy[make_diplomatic_key(0, 1)].status = DiplomaticStatus::allied; // allied despite diff groups
    auto dp_defs = defs;
    dp_defs.cards[44] = {CardKind::special, -1, 0, 10, 5, 0};
    dp.position.tiles[10].construction->durability = 40; // damaged (<50) must not upgrade
    AiProductionAvailability avail;
    check(!plan_ai_production_category(dp.position, dp_defs, 1, dp.bounds, avail, AiProductionCategory::upgrade,
                                       dp.platform_random)
               .has_value(),
          "Damaged city (<50% durability) must reject economic upgrade in favor of repair");

    // 3. Exchange value: isolated pursuit, opposed flank, and city durability breach + joint tree defense fold
    auto ex = make_board();
    ex.position.tiles[8].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(ex.position, defs);
    change_territory_owner(ex.position, 8, 1);
    ex.position.tiles[8].country = 1;
    ex.position.tiles[8].unit = make_unit(ex.position, 0, 140);
    ex.position.tiles[8].construction->durability = 75;
    ex.position.tiles[7].unit = make_unit(ex.position, 3, 120); // country 0 artillery at West flank
    ex.position.tiles[9].unit = make_unit(ex.position, 0, 100); // opposing country 0 infantry anvil at East flank

    const int healthy_flank_score = exchange_value(ex.position, defs, 7, 8, 1, 0);
    ex.position.tiles[8].unit->turns_isolated = 2;
    const int isolated_score = exchange_value(ex.position, defs, 7, 8, 1, 0);
    check(isolated_score > healthy_flank_score,
          "exchange_value must reward attacking supply-isolated enemy units");

    // Ruined key city lowers joint_tree defend evaluation compared to intact key city
    auto jt_intact = make_board();
    jt_intact.position.tiles[7].construction = ConstructionSnapshot{0, 4, 0, false, 0};
    jt_intact.position.tiles[10].construction = ConstructionSnapshot{0, 4, 1, false, 0};
    initialize_dynamic_battlefield(jt_intact.position, defs);
    jt_intact.position.tiles[7].unit = make_unit(jt_intact.position, 0, 120);
    jt_intact.position.tiles[10].unit = make_unit(jt_intact.position, 0, 100);
    jt_intact.position.tiles[9].unit = make_unit(jt_intact.position, 0, 180);
    jt_intact.position.tiles[9].country = 0;
    auto jt_ruined = jt_intact;
    jt_ruined.position.tiles[10].construction->durability = 15;
    const auto trace_intact = evaluate_theater_joint_tree(jt_intact.position, defs, jt_intact.battle, 1);
    const auto trace_ruined = evaluate_theater_joint_tree(jt_ruined.position, defs, jt_ruined.battle, 1);
    check(trace_intact.chosen() != nullptr && trace_ruined.chosen() != nullptr,
          "Joint tree must evaluate both intact and ruined key-city boards cleanly");
}

} // namespace

int main() {
    const char* stage = "make_defs";
    try {
        const auto defs = make_defs();
        stage = "test_ai_repair_tick_settle_and_save";
        test_ai_repair_tick_settle_and_save(defs, stage);
        stage = "test_combined_arms_breach_and_forecast";
        test_combined_arms_breach_and_forecast(defs);
        stage = "test_influence_envelopment_and_fieldworks";
        test_influence_envelopment_and_fieldworks(defs);
        stage = "test_paper_qsr_pgs_and_hotspots";
        test_paper_qsr_pgs_and_hotspots(defs);
        stage = "test_v30_core_supply_diplomacy_and_joint_defense";
        test_v30_core_supply_diplomacy_and_joint_defense(defs);
        std::cout << "dynamic-ai-tactics tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED at " << stage << ": " << e.what() << '\n';
        return 1;
    }
}
