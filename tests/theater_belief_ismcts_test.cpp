#include "persistence/game_save.hpp"
#include "persistence/save_validation.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/ai_tactics.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/trade.hpp"
#include "runtime/battle_messages.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4;
using namespace rules;
using namespace persistence;

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

CombatDefinitions make_defs() {
    CombatDefinitions d;
    // 0: infantry (type 0, mov 8, sight 4)
    d.armies.push_back({0, ArmyCategory::infantry, 0, 20, 26, 0, 1, 1, 160, 8, 5});
    // 1: cavalry (type 6, mov 12, sight 6)
    d.armies.push_back({6, ArmyCategory::cavalry, 0, 24, 30, 0, 1, 1, 180, 12, 6});
    // 2: artillery (type 11, mov 6, range 1..2)
    d.armies.push_back({11, ArmyCategory::artillery, 0, 26, 34, 0, 1, 2, 150, 6, 4});
    // 3: navy (type 14, mov 10, range 1..2)
    d.armies.push_back({14, ArmyCategory::navy, 0, 32, 40, 0, 1, 2, 220, 10, 6});
    // 4: fort (type 19, mov 0)
    d.armies.push_back({19, ArmyCategory::fort, 0, 18, 22, 0, 1, 2, 200, 0, 3});

    d.terrain_type_by_id[0] = 0; // plains
    d.terrain_type_by_id[1] = 1; // sea
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_penalties[1] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.terrain_movement[1] = 2;
    d.installation_penalties[0] = {15, 15, 25};
    d.installation_penalties[1] = {15, 15, 10};
    d.installation_penalties[2] = {20, 20, 30};

    d.construction_avoid[0] = {10, 15, 20, 25, 30, 35};
    d.construction_avoid[3] = {5, 10, 15};
    d.construction_avoid[4] = {0, 0, 0, 0, 0, 0};
    d.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    d.construction_supply[3] = {5, 10, 15};
    d.construction_supply[4] = {0, 0, 0, 0, 0, 0};
    d.construction_maximum_level[0] = 6;
    d.construction_maximum_level[3] = 3;
    d.construction_maximum_level[4] = 6;
    d.construction_recruits[0] = {{{0, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}};
    d.construction_recruits[3] = {{{14, 0}}, {{14, 0}}, {{14, 0}}};
    d.construction_income[0] = {{20, 4, 0}, {30, 8, 0}, {45, 12, 0}, {60, 16, 0}, {75, 20, 0}, {90, 24, 0}};
    d.construction_income[3] = {{15, 5, 0}, {25, 10, 0}, {35, 15, 0}};
    d.construction_income[4] = {{0, 0, 4}, {0, 0, 8}, {0, 0, 12}, {0, 0, 16}, {0, 0, 20}, {0, 0, 24}};
    d.capital_tax[0] = 40;

    for (int cid = 0; cid <= 36; ++cid) {
        d.cards[cid] = {CardKind::recruit, 0, 0, 60, 15, 0};
    }
    d.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    d.cards[17] = {CardKind::recruit, 6, 0, 60, 15, 0};
    d.cards[18] = {CardKind::recruit, 6, 1, 80, 20, 0};
    d.cards[27] = {CardKind::recruit, 11, 0, 80, 25, 0};
    d.cards[33] = {CardKind::recruit, 14, 0, 90, 30, 0};
    for (int cid = 37; cid <= 40; ++cid) {
        d.cards[cid] = {CardKind::fortress, 18 + (cid - 37), 0, 75, 25, 0};
    }
    d.cards[41] = {CardKind::installation, -1, 0, 30, 10, 0};
    d.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    d.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    d.cards[44] = {CardKind::special, 0, 0, 50, 20, 0};
    d.cards[45] = {CardKind::special, 0, 0, 40, 10, 0};
    d.cards[46] = {CardKind::special, 0, 0, 40, 10, 0};
    d.commanders[1] = CommanderDefinition{};
    d.items[0] = ItemDefinition{0, 0, -1};

    for (const char* cname : {"fra", "por", "others"}) {
        d.army_sets[cname][{0, 0}] = {0};
        d.army_sets[cname][{6, 0}] = {1};
        d.army_sets[cname][{11, 0}] = {2};
        d.army_sets[cname][{14, 0}] = {3};
        for (int ft = 18; ft <= 21; ++ft) d.army_sets[cname][{ft, 0}] = {4};
    }
    return d;
}

runtime::GameState make_grid_state(int width, int height, std::vector<int> centers, bool ai_controlled = true) {
    runtime::GameState s;
    s.content_id = "belief-ismcts-test/v1";
    s.position.grid = {width, height};
    s.position.tiles.resize(static_cast<std::size_t>(width * height));
    s.position.city_industry = true;
    s.position.dynamic_battlefield = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 2, 50, 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = std::move(centers);
    s.position.player_sector = -1;
    s.bounds = {0, 0, width, height};

    CombatCountrySnapshot c0{1, ai_controlled, 0.0f};
    c0.name = "fra";
    c0.army_country_name = "fra";
    c0.resources = {600, 200, 600};
    CombatCountrySnapshot c1{2, true, 0.0f};
    c1.name = "aus";
    c1.army_country_name = "others";
    c1.resources = {500, 180, 600};
    s.position.countries.emplace(0, c0);
    s.position.countries.emplace(1, c1);

    s.position.geographic_sectors.resize(static_cast<std::size_t>(width * height));
    for (int i = 0; i < width * height; ++i) {
        auto& tile = s.position.tiles[static_cast<std::size_t>(i)];
        tile.active = true;
        tile.terrain_id = 0;
        tile.movement_cost = 2;
        int best_sec = 0;
        int best_d = 999999;
        for (std::size_t k = 0; k < s.battle.command_centers.size(); ++k) {
            const int d = s.position.grid.distance(i, s.battle.command_centers[k]);
            if (d < best_d) {
                best_d = d;
                best_sec = static_cast<int>(k);
            }
        }
        s.position.geographic_sectors[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(best_sec);
    }
    return s;
}

std::uint64_t place_unit(runtime::GameState& s, int country, int tile, std::size_t def_idx, int strength, int sector,
                         bool transported = false) {
    auto& cell = s.position.tiles.at(static_cast<std::size_t>(tile));
    if (!cell.country) {
        cell.country = country;
        auto& order = s.position.countries.at(country).territory_order;
        if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
    } else if (*cell.country != country) {
        set_guest_country(s.position, tile, country);
    }
    CombatUnitSnapshot u{};
    u.definition_index = def_idx;
    u.strength = strength;
    u.maximum_strength = strength;
    u.movement = def_idx == 1 ? 12 : (def_idx == 3 ? 10 : (def_idx == 2 ? 6 : (def_idx == 4 ? 0 : 8)));
    u.identity = allocate_unit_identity(s.position);
    u.command_sector = sector;
    u.transported = transported;
    cell.unit = u;
    return u.identity;
}

void place_city(runtime::GameState& s, int country, int tile, int type, int level, int capital_id = -1,
                int objective = 0, int facility = 0) {
    auto& cell = s.position.tiles.at(static_cast<std::size_t>(tile));
    cell.country = country;
    ConstructionSnapshot c{type, level, capital_id, false, facility};
    cell.construction = c;
    cell.objective = objective;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
}

// Test 1: Mutating OR erasing a remembered-but-invisible enemy unit (and hidden guest units) must produce
// 100% bit-identical decisions across all 4 layers + full `advance_computer_play` turn!
void test_remembered_contact_mutation_and_vanish_zero_leak(const CombatDefinitions& defs) {
    auto base = make_grid_state(24, 4, {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24}, true);
    base.battle.round = 6;
    CombatCountrySnapshot c2{2, true, 0.0f};
    c2.name = "rus";
    c2.army_country_name = "others";
    base.position.countries.emplace(2, c2);
    initialize_theater_diplomacy(base.position, defs, base.battle, base.strategy_random);

    place_city(base, 0, 26, 0, 4, 0, 1); // (2,1), sight 4 -> sees cols 0..6
    place_unit(base, 0, 27, 0, 190, 0);  // (3,1), sight 4 -> sees cols 0..7
    place_unit(base, 0, 28, 1, 180, 0);  // (4,1), sight 6 -> sees cols 0..10
    base.position.countries.at(0).sector_budgets[0] = {300, 100, 0};

    // Unseen enemy territory (cols 18..23, all > dist 6 from col 4!):
    place_city(base, 1, 44, 0, 3, -1, 1); // (20,1)
    const auto u_city = place_unit(base, 1, 44, 0, 260, 2);
    const auto u_rem = place_unit(base, 1, 46, 0, 240, 2); // Remembered-but-invisible!
    // Unseen guest unit of country 1 standing on country 2's tile 45:
    base.position.tiles[45].country = 2;
    base.position.countries.at(2).territory_order.push_back(45);
    place_unit(base, 1, 45, 2, 180, 2);

    // Seed remembered contact at tile 46 (seen 1 round ago):
    TheaterContact tc{};
    tc.owner = 1;
    tc.last_tile = 46;
    tc.strength = 240;
    tc.seen_round = 5;
    tc.category = static_cast<std::int8_t>(ArmyCategory::infantry);
    tc.movement = 8;
    base.position.countries.at(0).observed_contacts[u_rem] = tc;
    (void)u_city;

    const auto vis = compute_theater_visibility(base.position, defs, 0);
    expect(vis[44] == 0 && vis[45] == 0 && vis[46] == 0, "Target enemy tiles must be strictly outside visibility");

    // P2a: mutate live HP, definition_index, transported, commander, objective on remembered-but-invisible tile 46 + 44 + 45
    auto p2a = base;
    p2a.position.tiles[46].unit->strength = 1;
    p2a.position.tiles[46].unit->definition_index = 2;
    p2a.position.tiles[46].unit->transported = true;
    p2a.position.tiles[46].unit->objective = 1;
    p2a.position.tiles[46].unit->commander = CommanderSnapshot{1, {3, 3, 3, 3, 3, 3, 3}, 1, {0, 0}, false, 0};
    p2a.position.tiles[44].unit->strength = 1;
    p2a.position.tiles[45].unit->strength = 1;

    // P2b: completely erase live units on remembered-but-invisible tile 46 & unseen guest tile 45
    auto p2b = base;
    p2b.position.tiles[46].unit.reset();
    p2b.position.tiles[45].unit.reset();
    set_guest_country(p2b.position, 45, std::nullopt);
    p2b.position.tiles[44].unit.reset();

    auto verify_same = [&](const runtime::GameState& alt, const char* tag) {
        // Layer 1a: Diplomacy
        auto d1 = base, d2 = alt;
        auto sr1 = d1.strategy_random, sr2 = d2.strategy_random;
        evaluate_theater_diplomacy(d1.position, defs, d1.battle, 0, &sr1, nullptr);
        evaluate_theater_diplomacy(d2.position, defs, d2.battle, 0, &sr2, nullptr);
        expect(d1.position.diplomacy == d2.position.diplomacy &&
                   d1.position.diplomatic_events == d2.position.diplomatic_events,
               tag);

        // Layer 1b: Belief & Joint Tree
        const auto b1 = build_theater_belief_state(base.position, defs, base.battle, 0, vis);
        const auto b2 = build_theater_belief_state(alt.position, defs, alt.battle, 0, vis);
        expect(b1.info_set_hash == b2.info_set_hash && b1.vanished_contacts == b2.vanished_contacts &&
                   b1.sector_beliefs == b2.sector_beliefs && b1.tile_beliefs == b2.tile_beliefs,
               tag);
        const auto jt1 = evaluate_theater_joint_tree(base.position, defs, base.battle, 0);
        const auto jt2 = evaluate_theater_joint_tree(alt.position, defs, alt.battle, 0);
        expect(jt1.summaries == jt2.summaries && jt1.candidates == jt2.candidates &&
                   jt1.chosen_candidate_id == jt2.chosen_candidate_id && jt1.contacts == jt2.contacts,
               tag);

        // Layer 2: Front & Recruitment & Production & Influence
        auto f1 = base, f2 = alt;
        review_front(f1.position, defs, f1.battle, 0);
        review_front(f2.position, defs, f2.battle, 0);
        expect(f1.position.countries.at(0).front == f2.position.countries.at(0).front, tag);
        expect(front_recruitment(f1.position, defs, 0, f1.position.countries.at(0).front) ==
                   front_recruitment(f2.position, defs, 0, f2.position.countries.at(0).front),
               tag);
        expect(compute_tactical_hotspots(f1.position, defs, 0, vis) ==
                   compute_tactical_hotspots(f2.position, defs, 0, vis),
               tag);

        // Layer 3: Full-turn lockstep `advance_computer_play` invariance!
        auto t1 = base, t2 = alt;
        for (int tick = 0; tick < 80 && t1.turn.current_country == 0; ++tick) {
            const auto r1 = runtime::advance_computer_play(t1, defs, AiPolicy::enhanced);
            const auto r2 = runtime::advance_computer_play(t2, defs, AiPolicy::enhanced);
            expect(r1.status == r2.status && r1.plan == r2.plan,
                   "Full-turn advance_computer_play diverged on remembered-but-invisible perturbation");
            if (r1.status == AiTickStatus::country_advanced || r1.status == AiTickStatus::inactive) break;
        }
    };

    verify_same(p2a, "P2a remembered-contact mutation leaked");
    verify_same(p2b, "P2b remembered-contact vanish leaked");
}

// Test 2: Injecting unseen corridor blockers on land and ocean lanes must not leak into pathfinding/naval/reserve/joint-tree!
void test_pathfinding_corridor_blocker_zero_leak(const CombatDefinitions& defs) {
    auto base = make_grid_state(24, 4, {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24}, true);
    for (int col = 0; col < 24; ++col) {
        base.position.tiles[static_cast<std::size_t>(col + 3 * 24)].terrain_id = 1; // Ocean lane on row 3
    }
    place_city(base, 0, 26, 0, 4, 0, 1);         // (2,1)
    place_unit(base, 0, 27, 0, 180, 0);          // (3,1) land infantry
    place_unit(base, 0, 2 + 3 * 24, 3, 210, 0);  // (2,3) warship on sea lane
    place_city(base, 1, 22 + 2 * 24, 0, 3, -1, 1); // (22,2) coastal hostile city

    const auto vis = compute_theater_visibility(base.position, defs, 0);
    expect(vis[13 + 1 * 24] == 0 && vis[13 + 3 * 24] == 0, "Mid-corridor tiles must be invisible");

    // Inject 300-HP phantom enemy land blockers on rows 0..2 col 13 AND warship blocker on row 3 col 13!
    auto blocked = base;
    place_unit(blocked, 1, 13 + 0 * 24, 0, 300, 1);
    place_unit(blocked, 1, 13 + 1 * 24, 0, 300, 1);
    place_unit(blocked, 1, 13 + 2 * 24, 0, 300, 1);
    place_unit(blocked, 1, 13 + 3 * 24, 3, 300, 1);

    // 1. query_movement(fog_mask_units) must be 100% invariant to unseen corridor blockers!
    const auto m_land_a =
        query_movement(base.position, defs, 27, {0, true, 24, vis, MovementVisibilityMode::fog_mask_units});
    const auto m_land_b =
        query_movement(blocked.position, defs, 27, {0, true, 24, vis, MovementVisibilityMode::fog_mask_units});
    expect(m_land_a.destinations == m_land_b.destinations && m_land_a.nodes == m_land_b.nodes,
           "query_movement(fog_mask_units) leaked unseen land corridor blocker");

    const auto m_sea_a = query_movement(base.position, defs, 2 + 3 * 24,
                                        {0, true, 30, vis, MovementVisibilityMode::fog_mask_units});
    const auto m_sea_b = query_movement(blocked.position, defs, 2 + 3 * 24,
                                        {0, true, 30, vis, MovementVisibilityMode::fog_mask_units});
    expect(m_sea_a.destinations == m_sea_b.destinations && m_sea_a.nodes == m_sea_b.nodes,
           "query_movement(fog_mask_units) leaked unseen sea corridor blocker");

    // 2. Strategic candidates (naval_deployment), review_front (assign_reserve + assign_overseas_expedition), Joint Tree
    auto pr1 = base.platform_random, pr2 = blocked.platform_random;
    const auto st1 = query_ai_strategic_candidates(base.position, defs, 0, 2 + 3 * 24, base.bounds,
                                                   AiStrategyContext{0, 0, 0, true}, pr1, vis);
    const auto st2 = query_ai_strategic_candidates(blocked.position, defs, 0, 2 + 3 * 24, blocked.bounds,
                                                   AiStrategyContext{0, 0, 0, true}, pr2, vis);
    expect(st1 == st2, "naval_deployment / query_ai_strategic_candidates leaked unseen sea corridor blocker");

    auto rf1 = base, rf2 = blocked;
    review_front(rf1.position, defs, rf1.battle, 0);
    review_front(rf2.position, defs, rf2.battle, 0);
    expect(rf1.position.countries.at(0).front == rf2.position.countries.at(0).front,
           "review_front / assign_reserve leaked unseen corridor blocker");

    const auto jt1 = evaluate_theater_joint_tree(base.position, defs, base.battle, 0);
    const auto jt2 = evaluate_theater_joint_tree(blocked.position, defs, blocked.battle, 0);
    expect(jt1.candidates == jt2.candidates && jt1.chosen_candidate_id == jt2.chosen_candidate_id,
           "evaluate_theater_joint_tree ReachabilityCache leaked unseen corridor blocker");

    // 3. Authoritative unrestricted query_movement STILL respects real blockers!
    const auto auth_a = query_movement(base.position, defs, 2 + 3 * 24, {0, true, 30});
    const auto auth_b = query_movement(blocked.position, defs, 2 + 3 * 24, {0, true, 30});
    expect(auth_a.destinations != auth_b.destinations,
           "Authoritative unrestricted movement must still respect real blocking units");
}

// Test 3: Zero-sight tiles (farms, empty owned tiles, unbuilt objectives, fieldworks, hotspots, production, garrison)
void test_zero_sight_tiles_production_garrison_influence_zero_leak(const CombatDefinitions& defs) {
    auto base = make_grid_state(24, 4, {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24}, true);
    place_city(base, 0, 26, 0, 4, 0, 1); // (2,1), sight 4 -> sees up to col 6
    base.position.tiles[26].construction->durability = 55;
    place_unit(base, 0, 27, 0, 180, 0);
    base.position.countries.at(0).sector_budgets[0] = {400, 150, 0};
    base.position.countries.at(0).sector_budgets[2] = {400, 150, 0};

    // Zero-sight owned farm & empty owned tile far out at cols 18..19:
    place_city(base, 0, 18 + 1 * 24, 4, 2, -1, 0); // Farm (type 4 -> sight 0!)
    base.position.tiles[19 + 1 * 24].country = 0;
    base.position.countries.at(0).territory_order.push_back(19 + 1 * 24);

    const auto vis = compute_theater_visibility(base.position, defs, 0);
    expect(vis[18 + 1 * 24] == 1 && vis[20 + 1 * 24] == 0,
           "Farm self-tile is known (radius 0) while adjacent tile 20 is strictly invisible");

    auto alt = base;
    // Inject unseen enemies right next to zero-sight farm and empty owned tile!
    place_unit(alt, 1, 20 + 1 * 24, 0, 280, 2);
    place_unit(alt, 1, 20 + 2 * 24, 2, 200, 2);

    const auto avail_b = ai_production_availability(base.position, defs, 0);
    const auto avail_a = ai_production_availability(alt.position, defs, 0);
    for (auto cat : {AiProductionCategory::land, AiProductionCategory::navy, AiProductionCategory::fortress,
                     AiProductionCategory::installation, AiProductionCategory::upgrade, AiProductionCategory::transport}) {
        auto r1 = base.platform_random, r2 = alt.platform_random;
        const auto p1 = plan_ai_production_category(base.position, defs, 0, base.bounds, avail_b, cat, r1, vis);
        const auto p2 = plan_ai_production_category(alt.position, defs, 0, alt.bounds, avail_a, cat, r2, vis);
        expect(p1 == p2, "plan_ai_production_category leaked unseen enemy near zero-sight tile");
    }

    expect(ai_nearby_threat(base.position, defs, 18 + 1 * 24, base.bounds, vis) ==
               ai_nearby_threat(alt.position, defs, 18 + 1 * 24, alt.bounds, vis),
           "ai_nearby_threat leaked unseen enemy near zero-sight farm");
    expect(reserve_ai_garrison(base.position, defs, 27, true, vis) ==
               reserve_ai_garrison(alt.position, defs, 27, true, vis),
           "reserve_ai_garrison leaked unseen enemy");
    expect(threatened_objective(base.position, defs, 18 + 1 * 24, true, vis) ==
               threatened_objective(alt.position, defs, 18 + 1 * 24, true, vis),
           "threatened_objective leaked unseen enemy");
    expect(plan_ai_repair(base.position, defs, 0, base.bounds, vis) ==
               plan_ai_repair(alt.position, defs, 0, alt.bounds, vis),
           "plan_ai_repair leaked unseen enemy");
    expect(plan_ai_fieldworks(base.position, defs, 0, base.bounds, base.battle.round, vis) ==
               plan_ai_fieldworks(alt.position, defs, 0, alt.bounds, alt.battle.round, vis),
           "plan_ai_fieldworks leaked unseen enemy");
    expect(compute_tactical_hotspots(base.position, defs, 0, vis) ==
               compute_tactical_hotspots(alt.position, defs, 0, vis),
           "compute_tactical_hotspots leaked unseen enemy");
    expect(artillery_screen_value(base.position, defs, 0, 19 + 1 * 24, ArmyCategory::artillery, vis) ==
               artillery_screen_value(alt.position, defs, 0, 19 + 1 * 24, ArmyCategory::artillery, vis),
           "artillery_screen_value leaked unseen enemy");
}

// Test 4: Exact DBN negative-observation Bayes conditioning shifts posterior onto unseen pass & prunes when swept empty!
void test_dbn_negative_observation_bayes_shift(const CombatDefinitions& defs) {
    // 20x10 grid: central mountain barrier on rows 3..6, cols 8..16 -> North pass (rows 0..2) vs South pass (rows 7..9).
    auto s = make_grid_state(20, 10, {2 + 4 * 20, 15 + 4 * 20}, true);
    s.battle.round = 4;
    for (int r = 3; r <= 6; ++r) {
        for (int c = 8; c <= 16; ++c) {
            s.position.tiles[static_cast<std::size_t>(r * 20 + c)].active = false;
        }
    }
    place_city(s, 0, 1 + 4 * 20, 0, 3, 0, 1); // Far west (1,4), sight 4 -> sees cols 0..5 only

    // Vanished enemy cavalry contact last seen at junction (7, 4) on round 3 (age=1, mov=12 -> 6 hexes into North & South passes!)
    TheaterContact tc{};
    tc.owner = 1;
    tc.last_tile = 7 + 4 * 20;
    tc.strength = 220;
    tc.seen_round = 3;
    tc.category = static_cast<std::int8_t>(ArmyCategory::cavalry);
    tc.movement = 12;
    s.position.countries.at(0).observed_contacts[777] = tc;

    // Case A: Both passes unseen -> both North (rows 0..3) and South (rows 6..9) have probability mass!
    const auto vis_none = compute_theater_visibility(s.position, defs, 0);
    const auto b_none = build_theater_belief_state(s.position, defs, s.battle, 0, vis_none);
    expect(b_none.vanished_contacts.size() == 1, "Expected 1 propagated contact");
    int north_mass_a = 0, south_mass_a = 0;
    for (const auto& cm : b_none.vanished_contacts[0].distribution) {
        const int r = cm.tile / 20;
        if (r <= 3) north_mass_a += cm.prob_permille;
        if (r >= 6) south_mass_a += cm.prob_permille;
    }
    expect(north_mass_a > 100 && south_mass_a > 100, "Both North and South passes must carry non-trivial prior mass");

    // Case B: Scout sweeps the entire North pass + junction (rows 0..5) empty while rows 7..9 remain unseen!
    auto swept_north = s;
    place_unit(swept_north, 0, 9 + 0 * 20, 1, 160, 0); // Cavalry at (9,0), sight 6 -> sees rows 0..6, NOT rows 7..9!
    place_unit(swept_north, 0, 5 + 1 * 20, 0, 160, 0); // Infantry at (5,1), sight 4 -> clears west half of North pass + junction (7,4)!
    const auto vis_north = compute_theater_visibility(swept_north.position, defs, 0);
    expect(vis_north[7 + 4 * 20] > 0 && vis_north[9 + 1 * 20] > 0 && vis_north[9 + 8 * 20] == 0,
           "North scout must observe junction & North pass while leaving South pass unseen");
    const auto b_north = build_theater_belief_state(swept_north.position, defs, swept_north.battle, 0, vis_north);
    expect(b_north.vanished_contacts.size() == 1, "Contact must survive on unseen South pass");
    int visible_mass = 0, south_mass_b = 0, total_mass_b = 0;
    for (const auto& cm : b_north.vanished_contacts[0].distribution) {
        if (vis_north[static_cast<std::size_t>(cm.tile)] > 0) visible_mass += cm.prob_permille;
        if (cm.tile / 20 >= 6) south_mass_b += cm.prob_permille;
        total_mass_b += cm.prob_permille;
    }
    expect(visible_mass == 0, "Negative-observation Bayes conditioning must assign 0 mass to visible empty tiles");
    expect(total_mass_b > 0 && south_mass_b * 100 >= total_mass_b * 80,
           "Sweeping North pass empty must shift >80% of surviving posterior onto unseen South pass");

    // Case C: Second scout sweeps South pass empty too -> entire maneuver envelope observed empty -> pruned!
    auto swept_both = swept_north;
    place_unit(swept_both, 0, 7 + 8 * 20, 1, 160, 0); // Cavalry at (7,8), sight 6 -> clears entire South pass too!
    const auto vis_both = compute_theater_visibility(swept_both.position, defs, 0);
    const auto b_both = build_theater_belief_state(swept_both.position, defs, swept_both.battle, 0, vis_both);
    expect(b_both.vanished_contacts.empty() && b_both.updated_contacts.empty(),
           "Sweeping 100% of maneuver envelope empty must prune contact (P(present) < 0.15)");
}

// Test 5: Sector strategic posture DBN distinguishes all 5 operational postures.
void test_dbn_sector_posture_inference(const CombatDefinitions& defs) {
    // 1. MassingOffense: enemy massed within dist <= 3 of our key city
    {
        auto s = make_grid_state(24, 4, {2 + 1 * 24, 12 + 1 * 24}, true);
        place_city(s, 0, 11 + 1 * 24, 0, 4, 0, 1);
        place_unit(s, 0, 11 + 1 * 24, 0, 180, 1);
        place_unit(s, 1, 13 + 1 * 24, 0, 260, 1);
        place_unit(s, 1, 14 + 1 * 24, 1, 240, 1);
        const auto vis = compute_theater_visibility(s.position, defs, 0);
        const auto b = build_theater_belief_state(s.position, defs, s.battle, 0, vis);
        expect(b.sector_beliefs[1].posture.map_posture == EnemyPosture::massing_offense,
               "Expected MassingOffense posture when hostile units mass adjacent to own key city");
    }
    // 2. DefensiveConsolidation: enemy entrenched in forts/cities/trenches away from our cities
    {
        auto s = make_grid_state(24, 4, {2 + 1 * 24, 16 + 1 * 24}, true);
        place_city(s, 0, 2 + 1 * 24, 0, 4, 0, 1);
        place_unit(s, 0, 13 + 1 * 24, 1, 160, 1); // Scout observing enemy fortress line
        place_city(s, 1, 17 + 1 * 24, 0, 3, -1, 0);
        place_unit(s, 1, 17 + 1 * 24, 4, 220, 1); // Fort in city
        s.position.tiles[17 + 2 * 24].installation = 0;
        s.position.tiles[17 + 2 * 24].installation_durability = 100;
        place_unit(s, 1, 17 + 2 * 24, 0, 180, 1); // Infantry in trench
        const auto vis = compute_theater_visibility(s.position, defs, 0);
        const auto b = build_theater_belief_state(s.position, defs, s.battle, 0, vis);
        expect(b.sector_beliefs[1].posture.map_posture == EnemyPosture::defensive_consolidation,
               "Expected DefensiveConsolidation posture for entrenched enemy forts/trenches");
    }
    // 3. AmphibiousStaging: embarked transports & warships staged on sea/port
    {
        auto s = make_grid_state(24, 4, {2 + 1 * 24, 16 + 1 * 24}, true);
        for (int c = 14; c < 24; ++c) {
            s.position.tiles[static_cast<std::size_t>(c + 2 * 24)].terrain_id = 1;
            s.position.tiles[static_cast<std::size_t>(c + 3 * 24)].terrain_id = 1;
        }
        place_city(s, 0, 2 + 1 * 24, 0, 4, 0, 1);
        place_unit(s, 0, 14 + 2 * 24, 3, 180, 1); // Scout ship
        place_city(s, 1, 18 + 2 * 24, 3, 2, -1, 0);
        place_unit(s, 1, 18 + 2 * 24, 3, 240, 1);
        place_unit(s, 1, 17 + 3 * 24, 0, 200, 1, true); // Embarked invasion corps
        const auto vis = compute_theater_visibility(s.position, defs, 0);
        const auto b = build_theater_belief_state(s.position, defs, s.battle, 0, vis);
        expect(b.sector_beliefs[1].posture.map_posture == EnemyPosture::amphibious_staging,
               "Expected AmphibiousStaging posture for embarked transports & warships");
    }
    // 4. Withdrawal: re-sighted enemy contacts retreating away from our key city with heavy casualties
    {
        auto s = make_grid_state(24, 4, {2 + 1 * 24, 14 + 1 * 24}, true);
        s.battle.round = 5;
        place_city(s, 0, 2 + 1 * 24, 0, 4, 0, 1);
        place_unit(s, 0, 15 + 1 * 24, 1, 180, 1); // Scout at col 15
        const auto foe_id = place_unit(s, 1, 19 + 1 * 24, 0, 90, 1); // Damaged & retreated to col 19
        TheaterContact prev{};
        prev.owner = 1;
        prev.last_tile = 14 + 1 * 24; // Was closer (col 14) with 240 HP!
        prev.strength = 240;
        prev.seen_round = 4;
        s.position.countries.at(0).observed_contacts[foe_id] = prev;
        const auto vis = compute_theater_visibility(s.position, defs, 0);
        const auto b = build_theater_belief_state(s.position, defs, s.battle, 0, vis);
        expect(b.sector_beliefs[1].posture.map_posture == EnemyPosture::withdrawal,
               "Expected Withdrawal posture when re-sighted enemy retreats & loses >25% HP");
    }
    // 5. Dormant: >25% recon coverage with zero observed or vanished enemies
    {
        auto s = make_grid_state(24, 4, {2 + 1 * 24, 16 + 1 * 24}, true);
        place_city(s, 0, 2 + 1 * 24, 0, 4, 0, 1);
        place_unit(s, 0, 16 + 1 * 24, 1, 180, 1); // Cavalry covers Sector 1 completely
        const auto vis = compute_theater_visibility(s.position, defs, 0);
        const auto b = build_theater_belief_state(s.position, defs, s.battle, 0, vis);
        expect(b.sector_beliefs[1].posture.map_posture == EnemyPosture::dormant,
               "Expected Dormant posture in well-scouted empty sector");
    }
}

// Test 6: SO-ISMCTS hedges against flank ambush from a high-uncertainty vanished corps & preserves 100% RNG isolation.
void test_ismcts_flank_ambush_hedging_and_rng_isolation(const CombatDefinitions& defs) {
    auto s = make_grid_state(24, 4, {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24}, true);
    s.battle.round = 4;
    place_city(s, 0, 10 + 1 * 24, 0, 4, 0, 1); // Sector 1 key city (col 10)
    place_city(s, 0, 18 + 1 * 24, 0, 4, 1, 1); // Sector 2 key city (col 18) -> sees cols 14..22!
    place_unit(s, 0, 9 + 1 * 24, 1, 210, 1);
    place_unit(s, 0, 17 + 1 * 24, 1, 200, 2);  // Sector 2 mobile reserve
    place_city(s, 1, 13 + 1 * 24, 0, 3, -1, 1); // Sector 1 offensive target
    place_unit(s, 1, 13 + 1 * 24, 0, 180, 1);

    // Vanished 280-HP enemy cavalry corps last seen just outside Sector 2's visibility at col 23 (unseen if city at 17!)
    // Move Sector 2 city to col 17 so col 23 is unseen (dist 6 > sight 4):
    auto h = make_grid_state(24, 4, {2 + 1 * 24, 10 + 1 * 24, 19 + 1 * 24}, true);
    h.battle.round = 4;
    place_city(h, 0, 9 + 1 * 24, 0, 4, 0, 1);  // Sector 1 capital (col 9)
    place_city(h, 0, 17 + 1 * 24, 0, 4, 1, 1); // Sector 2 capital (col 17, sight 4 -> sees cols 13..21)
    place_unit(h, 0, 8 + 1 * 24, 1, 220, 1);
    place_unit(h, 0, 16 + 1 * 24, 0, 190, 2);  // Infantry (sight 4 -> sees cols 12..20)
    place_city(h, 1, 11 + 1 * 24, 0, 3, -1, 1);
    place_unit(h, 1, 11 + 1 * 24, 0, 220, 1);
    // Remembered vanished 280-HP enemy corps at col 23 (unseen, dist 6 from col 17 -> reachable in W1 flank_ambush!)
    TheaterContact vanished{};
    vanished.owner = 1;
    vanished.last_tile = 23 + 1 * 24;
    vanished.strength = 280;
    vanished.seen_round = 3;
    vanished.category = static_cast<std::int8_t>(ArmyCategory::cavalry);
    vanished.movement = 12;
    h.position.countries.at(0).observed_contacts[9001] = vanished;
    place_unit(h, 1, 23 + 1 * 24, 1, 280, 2);

    const auto br_before = h.battle_random.state();
    const auto pr_before = h.platform_random.state();
    const auto sr_before = h.strategy_random.state();

    JointSearchConfig cfg{};
    cfg.max_node_budget = 140;
    const auto ismcts_trace = evaluate_theater_joint_tree(h.position, defs, h.battle, 0, cfg);

    expect(h.battle_random.state() == br_before && h.platform_random.state() == pr_before &&
               h.strategy_random.state() == sr_before,
           "SO-ISMCTS must never mutate BattleRandom, PlatformRandom, or StrategyRandom");
    expect(!ismcts_trace.fell_back_to_local && ismcts_trace.chosen() != nullptr,
           "SO-ISMCTS must select a feasible COA under vanished-contact uncertainty");
    expect(ismcts_trace.determinizations_used >= 3,
           "SO-ISMCTS must activate K>=3 determinizations when vanished contacts exist");

    // Verify W1 flank_ambush actually differentiates worst-case vs expected score on aggressive overcommitment!
    bool found_risk_spread = false;
    for (const auto& c : ismcts_trace.candidates) {
        if (c.feasible && c.worst_belief_score <= c.expected_belief_score && !c.binding_determinization.empty()) {
            if (c.worst_belief_score < c.expected_belief_score || c.binding_determinization == "flank_ambush") {
                found_risk_spread = true;
            }
        }
    }
    expect(found_risk_spread, "SO-ISMCTS must evaluate worst-case flank ambush determinization against nominal belief");

    // Verify disabling ISMCTS cleanly falls back to K=1:
    auto ablated_defs = defs;
    ablated_defs.ai_ablation.disable_ismcts_ensemble = true;
    const auto k1_trace = evaluate_theater_joint_tree(h.position, ablated_defs, h.battle, 0, cfg);
    expect(k1_trace.determinizations_used == 1, "disable_ismcts_ensemble must force K=1");
    (void)s;
}

// Test 7: Bounded Hagelbäck active recon steers unengaged cavalry toward fog frontier without breaking combat/defense/classic.
void test_active_recon_cavalry_bounded_scouting(const CombatDefinitions& defs) {
    // 20x7 grid: friendly cities on West (cols 1..6 fully visible), unseen frontier on East (cols 12..19).
    auto s = make_grid_state(20, 7, {4 + 3 * 20, 15 + 3 * 20}, true);
    place_city(s, 0, 1 + 3 * 20, 0, 3, 0, 0);
    place_city(s, 0, 4 + 1 * 20, 0, 2, -1, 0);
    place_city(s, 0, 4 + 5 * 20, 0, 2, -1, 0);
    // Unengaged healthy cavalry at (8, 3), facing unseen frontier to the East (cols 15..19):
    const int cav_tile = 8 + 3 * 20;
    place_unit(s, 0, cav_tile, 1, 180, 0);

    const auto vis = compute_theater_visibility(s.position, defs, 0);
    const auto belief = build_theater_belief_state(s.position, defs, s.battle, 0, vis);
    expect(!belief.hot_recon_blocks.empty(), "Expected frontier hot_recon_blocks on East fog boundary");

    const int delta_east = compute_scout_recon_delta(s.position, vis, belief, cav_tile, 11 + 3 * 20, 6);
    const int delta_west = compute_scout_recon_delta(s.position, vis, belief, cav_tile, 5 + 3 * 20, 6);
    expect(delta_east > 0 && delta_east > delta_west,
           "Moving cavalry East toward fog frontier must have strictly higher recon delta than moving West");

    const AiUnitRequest req{cav_tile, {AiCategory::tactical_move, AiCategory::attack, AiCategory::wait}};
    const auto scout_plan = plan_ai_engagement(s.position, defs, 0, s.bounds, req, nullptr, vis, &belief);
    expect(scout_plan.has_value() && scout_plan->kind == AiPlanKind::move_or_wait &&
               (scout_plan->intermediate % 20) > (cav_tile % 20),
           "Unengaged healthy cavalry should advance East to lift frontier fog");

    // Ablating active recon removes the scouting move when no enemy/objective exists!
    auto no_recon_defs = defs;
    no_recon_defs.ai_ablation.disable_active_recon = true;
    const auto no_recon_plan = plan_ai_engagement(s.position, no_recon_defs, 0, s.bounds, req, nullptr, vis, &belief);
    expect(!no_recon_plan.has_value(),
           "disable_active_recon must suppress active scouting bonus cleanly");

    // Engaged cavalry with a vulnerable visible enemy to the West MUST attack instead of scouting East!
    auto combat = s;
    place_unit(combat, 1, 6 + 3 * 20, 0, 40, 0);
    const auto cvis = compute_theater_visibility(combat.position, defs, 0);
    const auto cbelief = build_theater_belief_state(combat.position, defs, combat.battle, 0, cvis);
    const auto atk_plan = plan_ai_engagement(combat.position, defs, 0, combat.bounds, req, nullptr, cvis, &cbelief);
    expect(atk_plan.has_value() &&
               (atk_plan->kind == AiPlanKind::attack || atk_plan->kind == AiPlanKind::move_attack) &&
               atk_plan->destination == 6 + 3 * 20,
           "Profitable combat attack must always override bounded active recon bonus");

    // Classic (!city_industry) mode must NEVER activate active recon!
    auto classic = s;
    classic.position.city_industry = false;
    const auto classic_plan = plan_ai_engagement(classic.position, defs, 0, classic.bounds, req, nullptr);
    expect(!classic_plan.has_value(), "Classic mode (!city_industry) must not apply theater active recon");
}

// Test 8: 1,000-unit 216x108 performance budget gate (p95 < 15 ms including K=5 SO-ISMCTS!).
void test_1000_unit_performance_budget(const CombatDefinitions& defs) {
    constexpr int W = 216;
    constexpr int H = 108;
    std::vector<int> centers;
    centers.reserve(20);
    for (int gy = 0; gy < 4; ++gy) {
        for (int gx = 0; gx < 5; ++gx) {
            centers.push_back((gx * 42 + 21) + (gy * 26 + 13) * W);
        }
    }
    auto s = make_grid_state(W, H, centers, true);
    s.battle.round = 8;

    // Add 10 additional countries (12 total, alternating groups 1 and 2)
    for (int cid = 2; cid < 12; ++cid) {
        CombatCountrySnapshot nat{(cid % 2) + 1, true, 0.0f};
        nat.name = "c" + std::to_string(cid);
        nat.army_country_name = "others";
        nat.resources = {600, 200, 800};
        s.position.countries.emplace(cid, nat);
    }

    // Place 1,000 units deterministically across the 216x108 map + key cities in all 20 sectors
    for (int sec = 0; sec < 20; ++sec) {
        const int cid = sec % 12;
        place_city(s, cid, centers[static_cast<std::size_t>(sec)], 0, 3, sec < 12 ? sec : -1, sec < 6 ? 1 : 0);
    }
    int placed = 0;
    for (int i = 0; i < W * H && placed < 1000; i += 23) {
        const auto& cell = s.position.tiles[static_cast<std::size_t>(i)];
        if (cell.unit) continue;
        const int cid = placed % 12;
        const int sec = s.position.geographic_sectors[static_cast<std::size_t>(i)];
        place_unit(s, cid, i, static_cast<std::size_t>(placed % 2), 180, sec);
        ++placed;
    }

    // Seed 48 vanished enemy contacts for country 0 on unseen enemy tiles!
    const auto vis0 = compute_theater_visibility(s.position, defs, 0);
    int seeded_contacts = 0;
    for (int i = 0; i < W * H && seeded_contacts < 48; ++i) {
        if (vis0[static_cast<std::size_t>(i)] > 0) continue;
        const auto& cell = s.position.tiles[static_cast<std::size_t>(i)];
        if (!cell.unit || !cell.force_country()) continue;
        if (!countries_hostile(s.position, 0, *cell.force_country())) continue;
        TheaterContact tc{};
        tc.owner = *cell.force_country();
        tc.last_tile = i;
        tc.strength = cell.unit->strength;
        tc.seen_round = 7 - (seeded_contacts % 3);
        tc.category = static_cast<std::int8_t>(defs.armies.at(cell.unit->definition_index).category);
        tc.movement = defs.armies.at(cell.unit->definition_index).movement;
        s.position.countries.at(0).observed_contacts[cell.unit->identity] = tc;
        ++seeded_contacts;
    }
    expect(seeded_contacts >= 40, "Expected >=40 vanished contacts on 1000-unit map");

    JointSearchConfig cfg{};
    cfg.max_node_budget = 128; // Triggers K=5 SO-ISMCTS!
    // Warmup
    const auto warm = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
    expect(warm.determinizations_used == 5, "Expected K=5 SO-ISMCTS on 1000-unit high-budget scenario");

    std::vector<double> samples_ms;
    samples_ms.reserve(20);
    for (int iter = 0; iter < 20; ++iter) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
        const auto t1 = std::chrono::steady_clock::now();
        expect(!trace.fell_back_to_local && trace.chosen() != nullptr, "1000-unit search must succeed");
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        samples_ms.push_back(ms);
    }
    std::sort(samples_ms.begin(), samples_ms.end());
    const double p95_ms = samples_ms[static_cast<std::size_t>(((samples_ms.size() - 1) * 95) / 100)];
    std::cout << "[perf] 1000-unit 216x108 DBN+ISMCTS(K=5) median=" << samples_ms[samples_ms.size() / 2]
              << "ms p95=" << p95_ms << "ms\n";
    expect(p95_ms < 15.0, "1000-unit DBN + K=5 SO-ISMCTS p95 latency exceeded 15.0 ms budget");
}

// Test 9: Rule symmetry under theater mode (0% AI defense_bonus cheat, 0% anti-human targeting bias) + classic preserved.
void test_theater_symmetry_zero_ai_cheat(const CombatDefinitions& defs) {
    auto s = make_grid_state(12, 4, {2 + 1 * 12, 9 + 1 * 12}, false);
    place_city(s, 0, 3 + 1 * 12, 0, 3, 0, 1);
    place_unit(s, 0, 3 + 1 * 12, 0, 180, 0);
    place_unit(s, 1, 4 + 1 * 12, 0, 180, 0);
    s.position.countries.at(0).defense_bonus = 0.25f;
    s.position.countries.at(1).defense_bonus = 0.25f;

    // 1. Theater mode: flipping ai_controlled must produce identical defense reduction & attack valuation!
    auto human_def = s;
    human_def.position.countries.at(0).ai_controlled = false;
    auto ai_def = s;
    ai_def.position.countries.at(0).ai_controlled = true;

    const float dr_human = tile_defense_reduction(human_def.position, defs, 3 + 1 * 12, ArmyCategory::infantry, false);
    const float dr_ai = tile_defense_reduction(ai_def.position, defs, 3 + 1 * 12, ArmyCategory::infantry, false);
    expect(std::fabs(dr_human - dr_ai) < 1e-6f, "Theater mode must have 0% hidden AI defense_bonus asymmetry");

    const float post_human = target_defense_reduction_after_hit(human_def.position, defs, 4 + 1 * 12, 3 + 1 * 12,
                                                                ArmyCategory::infantry, 30);
    const float post_ai =
        target_defense_reduction_after_hit(ai_def.position, defs, 4 + 1 * 12, 3 + 1 * 12, ArmyCategory::infantry, 30);
    expect(std::fabs(post_human - post_ai) < 1e-6f,
           "Theater target_defense_reduction_after_hit must have 0% AI defense_bonus asymmetry");

    const int av_human = ai_attack_value(human_def.position, defs, 4 + 1 * 12, 3 + 1 * 12);
    const int av_ai = ai_attack_value(ai_def.position, defs, 4 + 1 * 12, 3 + 1 * 12);
    expect(av_human == av_ai, "Theater ai_attack_value must have 0% anti-human targeting bias");

    const auto vis1 = compute_theater_visibility(human_def.position, defs, 1);
    const auto cand_h = query_ai_candidates(human_def.position, defs, 1, 4 + 1 * 12, human_def.bounds,
                                            AiCategory::tactical_move, true, vis1);
    const auto cand_a = query_ai_candidates(ai_def.position, defs, 1, 4 + 1 * 12, ai_def.bounds,
                                            AiCategory::tactical_move, true, vis1);
    expect(cand_h == cand_a, "Theater query_ai_candidates must have 0% anti-human targeting bias");

    // 2. Classic mode (!city_industry): original defense_bonus & human_tile rules remain intact!
    human_def.position.city_industry = false;
    ai_def.position.city_industry = false;
    const float cl_dr_h = tile_defense_reduction(human_def.position, defs, 3 + 1 * 12, ArmyCategory::infantry, false);
    const float cl_dr_a = tile_defense_reduction(ai_def.position, defs, 3 + 1 * 12, ArmyCategory::infantry, false);
    expect(cl_dr_a > cl_dr_h + 0.2f, "Classic mode must preserve original defense_bonus behavior");
    const int cl_av_h = ai_attack_value(human_def.position, defs, 4 + 1 * 12, 3 + 1 * 12);
    const int cl_av_a = ai_attack_value(ai_def.position, defs, 4 + 1 * 12, 3 + 1 * 12);
    expect(cl_av_h == cl_av_a + 40, "Classic mode must preserve original human_tile priority");
}

// Test 10: Portugal single-port emergency food-purchase deadlock fix (P1-3).
void test_portugal_single_port_emergency_food_purchase(const CombatDefinitions& defs) {
    auto s = make_grid_state(12, 4, {2 + 1 * 12}, true);
    auto& por = s.position.countries.at(0);
    por.name = "por";
    por.army_country_name = "por";
    por.resources = {9999, 500, 0}; // 9,999 gold, 0 food!
    por.sector_budgets[0] = {9999, 500, 0};
    // Max out admin_mob so reform is unavailable:
    por.reforms[static_cast<std::size_t>(ReformTrack::admin_mob)] = 6;
    place_city(s, 0, 2 + 1 * 12, 0, 4, 0, 1, 0);          // Lisbon city (NO market)
    s.position.tiles[3 + 1 * 12].terrain_id = 1;
    place_city(s, 0, 3 + 1 * 12, 3, 2, -1, 0, 1);         // Single port WITH market (facility == 1)!
    place_city(s, 0, 1 + 1 * 12, 4, 6, -1, 0, 0);         // Maxed level-6 farm (24 food/turn)
    // Station 6 units (consumption = 6 * 5 = 30 > 24 income -> active starvation!)
    for (int k = 0; k < 6; ++k) {
        place_unit(s, 0, (4 + k) + 0 * 12, 0, 160, 0);
    }

    const auto emergency = front_provisions(s.position, defs, 0);
    expect(emergency.has_value() && emergency->kind == AiPlanKind::trade && emergency->intermediate == 3 + 1 * 12,
           "Starving single-port nation with 9,999 gold & 0 food MUST buy food via port market instead of deadlocking");

    // Non-starving case with unmaxed farm should still proactively upgrade the farm first!
    auto proactive = s;
    proactive.position.countries.at(0).resources.food = 40; // 40 + 24 >= 30 (not starving!)
    proactive.position.tiles[1 + 1 * 12].construction->level = 2; // Upgradeable farm!
    proactive.position.countries.at(0).sector_budgets[0] = {500, 200, 0};
    const auto farm_plan = front_provisions(proactive.position, defs, 0);
    expect(farm_plan.has_value() && farm_plan->kind == AiPlanKind::card && farm_plan->card == 44,
           "Non-starving single-port nation with upgradeable farm must still prefer proactive farm upgrade");
}

// Test 11: Schema v26 / Career v31 roundtrip + DoctrineWeightProfile overrides.
void test_v26_v31_save_roundtrip_and_doctrine_overrides(const CombatDefinitions& defs) {
    auto s = make_grid_state(24, 4, {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24}, true);
    s.position.player_sector = 0;
    s.battle.round = 5;
    place_city(s, 0, 10 + 1 * 24, 0, 4, 0, 1);
    place_unit(s, 0, 11 + 1 * 24, 1, 190, 1);
    s.position.tiles[11 + 1 * 24].unit->battles_fought = 7;
    s.position.tiles[11 + 1 * 24].unit->cities_captured = 2;
    place_city(s, 1, 14 + 1 * 24, 0, 3, -1, 1);
    place_unit(s, 1, 14 + 1 * 24, 0, 170, 1);

    TheaterContact tc{};
    tc.owner = 1;
    tc.last_tile = 22 + 1 * 24;
    tc.strength = 180;
    tc.seen_round = 4;
    tc.category = static_cast<std::int8_t>(ArmyCategory::cavalry);
    tc.movement = 12;
    tc.transported = false;
    tc.prev_tile = 21 + 1 * 24;
    tc.prev_strength = 200;
    tc.prev_seen_round = 3;
    s.position.countries.at(0).observed_contacts[555] = tc;
    s.position.countries.at(0).sector_posture_prior[1] = {350, 250, 100, 150, 150};

    MeritEntry me{};
    me.round = 5;
    me.country = 0;
    me.commander_id = 1;
    me.merit_points = 40;
    me.fact_key = "captured_city";
    me.target_tile = 10 + 1 * 24;
    me.sector = 1;
    me.opponent_country = 1;
    me.causal_parent_index = -1;
    s.position.merit_ledger.push_back(me);

    NationalHonorAward award{};
    award.country = 0;
    award.commander_id = 1;
    award.round_awarded = 5;
    award.award_id = "test_honor";
    award.title = "Marshal of the Field";
    award.source_note = "test_source";
    award.fact_summary = "Captured Sector 1 objective";
    award.provenance = HonorProvenance::game_original;
    award.source_merit_indices = {0};
    s.position.national_honors.push_back(award);

    const auto bytes = encode_game_save(s, 9, defs);
    const auto decoded = decode_game_save(bytes, s.content_id, defs);
    expect(decoded.format_version == current_game_format && decoded.format_version == 26,
           "Expected current_game_format == 26");
    expect(decoded.state == s, "v26 save roundtrip must preserve all additive DBN/merit/honor/unit fields identically");

    runtime::CareerState career{};
    career.content_id = s.content_id;
    career.profile_content_id = "profile/v1";
    career.battle = s;
    career.battle_slot = "world1805-theater.btl";
    const auto cbytes = encode_career_save(career, 2, defs);
    const auto cdec = decode_career_save(cbytes, career.content_id, career.profile_content_id, defs);
    expect(cdec.format_version == current_career_format && cdec.format_version == 31,
           "Expected current_career_format == 31");
    expect(cdec.state == career, "v31 career roundtrip must preserve v26 battle state identically");

    // Verify DoctrineWeightProfile resolution & SeatStyleOverride
    CombatDefinitions styled = defs;
    SeatStyleOverride ov{};
    ov.forced_doctrine = OpeningDoctrine::defensive_depth;
    ov.weights = DoctrineWeightProfile{40, 195, 80, 50, 120, 150, 190, 60};
    styled.ai_ablation.seat_style_overrides[0] = ov;
    const auto prof = resolve_doctrine_profile(styled, s.position.countries.at(0), 0);
    expect(prof.depth_defense == 195 && prof.reserve_retention == 190,
           "SeatStyleOverride must override resolved DoctrineWeightProfile");
    const auto t_def = evaluate_theater_joint_tree(s.position, styled, s.battle, 0);
    expect(!t_def.fell_back_to_local && t_def.chosen() != nullptr,
           "Styled joint tree evaluation must succeed cleanly");
}

} // namespace

int main() {
    try {
        const auto defs = make_defs();
        auto run = [&](const char* name, auto fn) {
            try {
                fn(defs);
            } catch (const std::exception& e) {
                throw std::runtime_error(std::string(name) + ": " + e.what());
            }
        };
        run("test_remembered_contact_mutation_and_vanish_zero_leak", test_remembered_contact_mutation_and_vanish_zero_leak);
        run("test_pathfinding_corridor_blocker_zero_leak", test_pathfinding_corridor_blocker_zero_leak);
        run("test_zero_sight_tiles_production_garrison_influence_zero_leak", test_zero_sight_tiles_production_garrison_influence_zero_leak);
        run("test_dbn_negative_observation_bayes_shift", test_dbn_negative_observation_bayes_shift);
        run("test_dbn_sector_posture_inference", test_dbn_sector_posture_inference);
        run("test_ismcts_flank_ambush_hedging_and_rng_isolation", test_ismcts_flank_ambush_hedging_and_rng_isolation);
        run("test_active_recon_cavalry_bounded_scouting", test_active_recon_cavalry_bounded_scouting);
        run("test_1000_unit_performance_budget", test_1000_unit_performance_budget);
        run("test_theater_symmetry_zero_ai_cheat", test_theater_symmetry_zero_ai_cheat);
        run("test_portugal_single_port_emergency_food_purchase", test_portugal_single_port_emergency_food_purchase);
        run("test_v26_v31_save_roundtrip_and_doctrine_overrides", test_v26_v31_save_roundtrip_and_doctrine_overrides);
        std::cout << "All 11 theater belief, SO-ISMCTS, active recon, symmetry & v26 tests passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
