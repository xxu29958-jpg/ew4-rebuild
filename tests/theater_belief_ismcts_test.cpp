#include "theater_belief_fixture.hpp"
#include "persistence/game_save.hpp"
#include "persistence/save_validation.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_oep_tactics.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/ai_tactics.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/decision_observer.hpp"
#include "rules/movement.hpp"
#include "rules/movement_action.hpp"
#include "algorithms/allocation.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_forward_internal.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/trade.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/battle_messages.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
using namespace ew4;
using namespace rules;
using namespace persistence;

using namespace ew4::test_theater;

#ifdef _WIN32
struct ScopedTimingPin {
    HANDLE proc{GetCurrentProcess()};
    HANDLE th{GetCurrentThread()};
    DWORD prev_proc_cls{GetPriorityClass(proc)};
    int prev_th_prio{GetThreadPriority(th)};
    DWORD_PTR prev_aff{0};
    THREAD_POWER_THROTTLING_STATE prev_pts{};
    BOOL has_prev_pts{FALSE};
    BOOL changed_pts{FALSE};

    ScopedTimingPin(const ScopedTimingPin&) = delete;
    ScopedTimingPin& operator=(const ScopedTimingPin&) = delete;

    ScopedTimingPin() {
        (void)SetPriorityClass(proc, ABOVE_NORMAL_PRIORITY_CLASS);
        (void)SetThreadPriority(th, THREAD_PRIORITY_HIGHEST);
        prev_pts.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
        has_prev_pts = GetThreadInformation(th, ThreadPowerThrottling, &prev_pts, sizeof(prev_pts));
        THREAD_POWER_THROTTLING_STATE pts{};
        pts.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
        pts.ControlMask = (has_prev_pts ? prev_pts.ControlMask : 0UL) | THREAD_POWER_THROTTLING_EXECUTION_SPEED;
        pts.StateMask = (has_prev_pts ? prev_pts.StateMask : 0UL) & ~static_cast<ULONG>(THREAD_POWER_THROTTLING_EXECUTION_SPEED);
        changed_pts = SetThreadInformation(th, ThreadPowerThrottling, &pts, sizeof(pts));
        prev_aff = SetThreadAffinityMask(th, static_cast<DWORD_PTR>(1ULL));
    }

    ~ScopedTimingPin() noexcept {
        if (prev_aff != 0) {
            (void)SetThreadAffinityMask(th, prev_aff);
        }
        if (changed_pts) {
            THREAD_POWER_THROTTLING_STATE restore_pts{};
            restore_pts.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
            if (has_prev_pts) {
                restore_pts.ControlMask = prev_pts.ControlMask;
                restore_pts.StateMask = prev_pts.StateMask;
            }
            (void)SetThreadInformation(th, ThreadPowerThrottling, &restore_pts, sizeof(restore_pts));
        }
        if (prev_th_prio != THREAD_PRIORITY_ERROR_RETURN) {
            (void)SetThreadPriority(th, prev_th_prio);
        }
        if (prev_proc_cls != 0) {
            (void)SetPriorityClass(proc, prev_proc_cls);
        }
    }
};
#else
struct ScopedTimingPin {};
#endif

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

void test_shared_scenario_numbers(const CombatDefinitions&) {
    const auto game = make_grid_state(24, 6, {26, 44});
    theater_search::AbstractTheaterWorld observed;
    observed.sectors.emplace_back().sector = 0;
    TheaterBeliefState belief{};
    belief.country = 0;
    belief.info_set_hash = belief.enemy_sample_seed = 0;
    auto& contact = belief.vanished_contacts.emplace_back();
    contact.identity = 100;
    contact.owner = 1;
    contact.present_prob_permille = 436;
    contact.discounted_strength = 80;
    contact.distribution = {{33, 0, 1000, 0}};
    auto strength = [&](int index) {
        const auto world = theater_search::sample_belief_determinization(game.position, belief, observed, index);
        return world.sectors.front().enemy_strength;
    };
    // First presence rolls are .431528 and .441439. The old second roll
    // (.026434) reused the first world's reservoir draw.
    CandidateDecision local(0, true);
    expect(strength(0) == 0 && strength(1) == 80, "Modal and first stochastic worlds must remain stable");
    expect(strength(2) == (CandidateDecision::built ? 0 : 80), "Second world reused the first reservoir roll");
    {
        CandidateDecision other(1, true);
        expect(strength(2) == 80, "An inactive perspective must keep its historical stream");
    }
    if constexpr (CandidateDecision::built) {
        belief.info_set_hash = 123;
        expect(strength(2) == 0 && strength(1) == 80 && strength(2) == 0,
               "Reordering candidates or changing the commit hash must not resample a shared world");
    }
    expect(observed.sectors.front().enemy_strength == 0, "Sampling must not mutate public observations");
}

void test_guest_market_information(const CombatDefinitions& defs) {
    auto base = make_grid_state(24, 4, {26, 35, 44}, true);
    auto& board = base.position;
    board.countries.emplace(2, CombatCountrySnapshot{3, true, 0.0f});
    board.diplomacy[{0, 1}].status = DiplomaticStatus::military_access;
    board.diplomacy[{1, 2}].status = DiplomaticStatus::war;
    board.diplomacy[{0, 2}].status = DiplomaticStatus::war;
    place_city(base, 1, 27, 0, 1, -1, 0, 1);
    place_unit(base, 0, 27, 0, 160, 0);
    place_unit(base, 2, 28, 0, 160, 0);
    place_unit(base, 1, 44, 0, 140, 2);
    board.countries.at(1).resources.food = 20;
    auto alt = base;
    alt.position.tiles[44].unit->definition_index = 1;
    const auto vis = compute_theater_visibility(board, defs, 0);
    expect(vis == compute_theater_visibility(alt.position, defs, 0) && !vis[44] && vis[28] &&
               city_entry_threatened(board, defs, 27, vis), "guest sees the attacker but not the host's rear army");
    {
        CandidateDecision host(1, true);
        expect(threatened_objective(board, defs, 1, 27, true) == 0 &&
                   threatened_objective(alt.position, defs, 1, 27, true) > 0,
               "the host still knows whether its only market is critical");
    }
    CandidateDecision visiting(0, true);
    expect(reserve_ai_garrison(board, defs, 27, true, vis) ==
               reserve_ai_garrison(alt.position, defs, 27, true, vis),
           "guest garrison inferred the host's hidden upkeep");
    expect(!reserve_ai_garrison(alt.position, defs, 27, true), "implicit guest vision leaked host food pressure");
    board.tiles[27].objective = 1;
    expect(reserve_ai_garrison(board, defs, 27, true, vis), "visible threatened objective lost its guard");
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
    expect(threatened_objective(base.position, defs, 0, 18 + 1 * 24, true, vis) ==
               threatened_objective(alt.position, defs, 0, 18 + 1 * 24, true, vis),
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
void test_contact_mass_conservation(const CombatDefinitions& defs) {
    // Each of these fixtures produced a 32-cell posterior of 342/1000. The
    // first rounded cell alone could not absorb the negative residual (#105).
    for (const auto& [second, expected] : {std::pair{51, 340}, {44, 341}}) {
        auto s = make_grid_state(9, 13, {58});
        s.battle.round = 6;
        place_city(s, 0, 58, 0, 3, 0, 1);
        place_city(s, 0, second, 0, 3);
        TheaterContact tc{};
        tc.owner = 1;
        tc.last_tile = 59;
        tc.strength = 220;
        tc.seen_round = 2;
        tc.category = static_cast<std::int8_t>(ArmyCategory::cavalry);
        tc.movement = 12;
        s.position.countries.at(0).observed_contacts[777] = tc;
        const auto seen = compute_theater_visibility(s.position, defs, 0);
        const auto belief = build_theater_belief_state(s.position, defs, s.battle, 0, seen);
        expect(belief.vanished_contacts.size() == 1, "Missing remembered object");
        const auto& contact = belief.vanished_contacts.front();
        expect(contact.present_prob_permille == expected && contact.distribution.size() == 32,
               "Changed presence probability or posterior support");
        int sum = 0;
        std::set<int> unique;
        for (const auto& cell : contact.distribution) {
            expect(!seen.at(cell.tile) && cell.prob_permille > 0 && unique.insert(cell.tile).second,
                   "Visible, repeated, or nonpositive cell");
            sum += cell.prob_permille;
        }
        expect(sum == expected, "Location masses do not sum to probability of presence");
    }
}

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
    // Remembered vanished 280-HP enemy corps at col 23 (unseen, dist 6 from col 17 -> inside the posterior maneuver envelope)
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

    // Posterior sampling should produce a lower-tail risk spread for at least one root action.
    bool found_risk_spread = false;
    for (const auto& c : ismcts_trace.candidates) {
        if (c.feasible && c.worst_belief_score <= c.expected_belief_score && !c.binding_determinization.empty()) {
            if (c.worst_belief_score < c.expected_belief_score) {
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

// Test 8: 1,000-unit 216x108 performance budget gate (p95 < 15 ms including iterative search at its default budget).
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
        tc.movement = static_cast<std::int8_t>(std::clamp(defs.armies.at(cell.unit->definition_index).movement, 0, 127));
        s.position.countries.at(0).observed_contacts[cell.unit->identity] = tc;
        ++seeded_contacts;
    }
    expect(seeded_contacts >= 40, "Expected >=40 vanished contacts on 1000-unit map");

    JointSearchConfig cfg{};
    cfg.max_node_budget = 96;
    [[maybe_unused]] const ScopedTimingPin timing_pin{};
    // Warm the same search and core before sampling its steady-state latency.
    for (int i = 0; i < 16; ++i) {
        const auto warm = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
        expect(warm.determinizations_used > 5 && warm.expanded_nodes > 5, "Expected iterative determinization and tree expansion at the default budget");
    }

    std::vector<double> samples_ms;
    samples_ms.reserve(20);
    for (int iter = 0; iter < 20; ++iter) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
        const auto t1 = std::chrono::steady_clock::now();
        expect(!trace.fell_back_to_local && trace.chosen() != nullptr, "1000-unit search must succeed");
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        samples_ms.push_back(ms);
        if (defs.ai_ablation.operator_trial.surge(0)) {
            expect(trace.surge_considered && trace.determinizations_used > 5 && trace.expanded_nodes > 5,
                   "active U probe and normal iterative budget");
            std::cout << "U sample=" << ms << " admitted=" << trace.surge_admitted
                      << " nodes=" << trace.expanded_nodes << " determinizations=" << trace.determinizations_used << "\n";
        }
    }
    std::sort(samples_ms.begin(), samples_ms.end());
    const double p95_ms = samples_ms[static_cast<std::size_t>(((samples_ms.size() - 1) * 95) / 100)];
    std::cout << "[perf] 1000-unit 216x108 DBN+ISMCTS(budget=96) median=" << samples_ms[samples_ms.size() / 2]
              << "ms p95=" << p95_ms << "ms\n";
    expect(p95_ms < 15.0, "1000-unit DBN + iterative SO-ISMCTS p95 latency exceeded 15.0 ms budget");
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

    s.position.countries.at(0).observed_contacts[8888] =
        TheaterContact{1, 44, 114, 5, static_cast<std::int8_t>(ArmyCategory::navy), 3, false, -1, 0, 0, 1, 1};

    const auto bytes = encode_game_save(s, 9, defs);
    const auto decoded = decode_game_save(bytes, s.content_id, defs);
    expect(decoded.format_version == current_game_format && decoded.format_version == 29,
           "Expected current_game_format == 29");
    expect(decoded.state == s && decoded.state.position.countries.at(0).observed_contacts.at(8888).min_range == 1 &&
               decoded.state.position.countries.at(0).observed_contacts.at(8888).max_range == 1,
           "v29 save roundtrip must preserve all additive DBN/merit/honor/unit/contact-range fields identically");

    runtime::CareerState career{};
    career.content_id = s.content_id;
    career.profile_content_id = "profile/v1";
    career.battle = s;
    career.battle_slot = "world1805-theater.btl";
    const auto cbytes = encode_career_save(career, 2, defs);
    const auto cdec = decode_career_save(cbytes, career.content_id, career.profile_content_id, defs);
    expect(cdec.format_version == current_career_format && cdec.format_version == 34,
           "Expected current_career_format == 34");
    expect(cdec.state == career, "v34 career roundtrip must preserve v29 battle state identically");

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

void test_shared_site_credit(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto g = make_grid_state(12, 6, {24,29});
    auto& b = g.position;
    place_city(g, 1, 24, 0, 4);
    place_city(g, 1, 29, 0, 2);
    place_city(g, 0, 35, 0, 3);
    CandidateDecision active(0, true);
    std::vector<SectorData> plan(2);
    for (int i = 0; i < 2; ++i) {
        plan[i].summary.sector = i;
        plan[i].summary.subfront_count = 1;
        auto& sf = plan[i].summary.subfronts[0];
        sf.target_tile = i ? 35 : 24;
        sf.own_strength = plan[i].summary.own_strength = 160;
        sf.attack_target_value = 48;
    }
    auto initial = build_initial_world(b, defs, 0, plan);
    expect(initial.sectors[0].sim_subfronts[0].single_transfer == CandidateDecision::built &&
           !initial.sectors[1].sim_subfronts[0].single_transfer, "public hostile site only");
    std::vector<std::uint8_t> visible(b.tiles.size());
    ReachabilityCache routes(b, defs, visible, 4);
    JointCandidate candidate;
    for (int i = 0; i < 2; ++i)
        candidate.directives.push_back(TheaterDirective{i, FrontMission::advance, 29, 80, {}, 2, 2, {}});
    std::vector<std::string> notes;
    auto combined = simulate_friendly_action_on_world(b, defs, 2, 0, visible, initial, {}, {}, routes, {},
        candidate.directives, candidate.switch_penalty, notes).first;
    for (auto& sector : combined.sectors) {
        auto& sf = sector.sim_subfronts[0];
        expect(sf.single_transfer == CandidateDecision::built && sf.state.target_tile == 29, "rebind claim");
        sf.state.attack_target_value = 48;
        sf.p_siege_capture = .75f;
        sf.advance_momentum_f = 12.5f;
    }
    auto separated = combined;
    separated.sectors[0].sim_subfronts[0].state.target_tile = 24;
    const auto& mine = b.countries.at(0);
    algorithms::OrderedTerms first, second, replay;
    const int common = evaluate_abstract_world(combined, defs, 0, mine, &first);
    const int unique = evaluate_abstract_world(separated, defs, 0, mine, &second);
    expect(unique - common == (CandidateDecision::built ? 50 : 0), "one site, two independent progress terms");
    expect(std::lround(*first.substitute(0, second)) == unique, "equal prefix, released right");
    expect(std::lround(*second.replay(*first.block(0), replay)) == common, "rebound shared receipt");
    expect(std::lround(*replay.substitute(0, second)) == unique, "reused terminal substitution");
    for (auto* world : {&combined, &separated}) {
        world->sectors[0].sim_subfronts[0].p_siege_capture = .125f;
    }
    expect(evaluate_abstract_world(combined, defs, 0, mine) == evaluate_abstract_world(separated, defs, 0, mine),
           "do not posit dependence where the ceiling says nothing");
}

void test_response_pressure_range(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(24, 6, {26, 44});
    place_city(game, 0, 26, 0, 3, 0, 0);
    place_city(game, 1, 28, 0, 3, 1, 0);
    place_unit(game, 0, 27, 0, 160, 0);
    place_unit(game, 1, 28, 0, 50, 0);
    const auto neighbor = place_unit(game, 1, 29, 0, 40, 0);
    const auto visible = compute_theater_visibility(game.position, defs, 0);
    const auto& nation = game.position.countries.at(0);
    CandidateDecision current(0, true);
    ReachabilityCache routes(game.position, defs, visible, 4);
    AbstractTheaterWorld sample;
    sample.sampled = true;
    for (int i = 0; i < 2; ++i) {
        auto& s = sample.sectors.emplace_back();
        s.sector = i;
        s.mission = FrontMission::defend;
        s.key_city_tile = s.target_tile = 28;
        s.visible_enemies = {{neighbor + i, 29, 60, 3, false, true, 1, ArmyCategory::infantry, false}};
        auto& line = s.sim_subfronts[0];
        s.enemy_strength = line.state.enemy_strength = 1000;
        s.own_strength = line.state.own_strength = 1;
        line.state.key_city_tile = 28;
        line.state.key_city_value = i ? 1'500'000'000 : 100;
        line.state.city_threatened = true;
        line.p_front_hold = 0.99f;
    }
    JointSearchConfig config;
    config.max_adversary_responses = 4;
    const int base = evaluate_abstract_world(sample, defs, 0, nation);
    int cursor = 0;
    LocalReplies paid;
    expect(paid.begin(sample), "Could not record paid responses");
    auto replies = enumerate_and_simulate_opponent_reactions(
        game.position, defs, 0, routes, sample, base, nation, config, cursor,
        nullptr, nullptr, nullptr, nullptr, nullptr, &paid);
    expect(cursor == 2 && replies.size() == 2 && replies.front().response.target_sector == 1,
           "A large pressure cannot be ordered behind a small pressure");
    const auto drop = std::int64_t{base} - replies.front().post_reaction_eval;
    expect(drop > std::numeric_limits<int>::max() && drop == replies.front().response.estimated_pressure,
           "Representable scores can differ by more than one signed int");
    if (!CandidateDecision::built) return;
    const auto& first = replies.back();
    const CounteractionOutcome hold{"hold_line", first.world, first.post_reaction_eval, 0, -1, -1, 1, true};
    search::TerminalCost receipt;
    expect(paid.select(sample, first, hold, receipt), "Missing source for the second region");
    int exact = 0, reduced = 0;
    auto full = enumerate_and_simulate_opponent_reactions(
        game.position, defs, 0, routes, hold.world, hold.post_counter_eval, nation, config, exact);
    auto combined = enumerate_and_simulate_opponent_reactions(
        game.position, defs, 0, routes, hold.world, hold.post_counter_eval, nation, config, reduced,
        nullptr, nullptr, nullptr, nullptr, nullptr, &paid);
    expect(full.size() == combined.size() && receipt.hits() == 1 && exact == reduced + 1,
           "A wide pressure must still permit an exact terminal read");
    for (std::size_t i = 0; i < full.size(); ++i)
        expect(full[i].response == combined[i].response && full[i].post_reaction_eval == combined[i].post_reaction_eval,
               "Composed pressure differs from direct evaluation");

    // Same draw, independent plans. Keep the receiver's coordination,
    // reserve, whole-state continuation and previously available leaf read.
    ResponseFailures view{routes, 0}, separate{routes, 0};
    SharedReactions shared{view, config.reserve_reach_turns};
    const auto run_plan = [&](const AbstractTheaterWorld& state, ResponseFailures& scope,
                              bool record, LocalReplies& parts, int expected_cost) {
        auto* tape = shared.prepare(record);
        const int score = evaluate_abstract_world(state, defs, 0, nation, tape);
        expect(parts.begin(state), "No local components");
        int charged = 0;
        bool cut = false;
        auto moves = enumerate_and_simulate_opponent_reactions(
            game.position, defs, 0, routes, state, score, nation, config, charged, &cut,
            nullptr, nullptr, &scope, nullptr, &parts, &shared);
        shared.finish(!cut);
        expect(!cut && charged == expected_cost && moves.size() == 2, "Unexpected local response charge");
        return moves;
    };
    LocalReplies producer, receiver;
    run_plan(sample, view, true, producer, 2);
    auto next = sample;
    next.command_coordination = 91;
    next.sectors.front().uncommitted_reserve_strength = 119;
    auto from_parts = run_plan(next, view, false, receiver, 1);
    int direct = 0;
    auto fresh = enumerate_and_simulate_opponent_reactions(
        game.position, defs, 0, routes, next, evaluate_abstract_world(next, defs, 0, nation), nation, config, direct);
    expect(direct == 2 && fresh.size() == from_parts.size(), "Missing reference reactions");
    for (std::size_t i = 0; i < fresh.size(); ++i) {
        const auto& a = fresh[i];
        const auto& b = from_parts[i];
        expect(a.response == b.response && a.post_reaction_eval == b.post_reaction_eval &&
               a.actor.id == b.actor.id && a.world.sectors == b.world.sectors &&
               a.world.command_coordination == b.world.command_coordination,
               "A shared response must restore the recipient's full state");
    }
    const auto& picked = from_parts.front();
    CounteractionOutcome stay{"hold_line", picked.world, picked.post_reaction_eval, 0, -1, -1, 1, true};
    search::TerminalCost inherited;
    expect(receiver.select(next, picked, stay, inherited), "Restored response lost its own continuation");
    int paid_after = 0;
    auto result = enumerate_and_simulate_opponent_reactions(
        game.position, defs, 0, routes, stay.world, stay.post_counter_eval, nation, config, paid_after,
        nullptr, nullptr, nullptr, nullptr, nullptr, &receiver);
    expect(inherited.hits() == 1 && paid_after == 1 && result.size() == 2, "Lost an existing terminal saving");
    int reference_cost = 0;
    auto reference = enumerate_and_simulate_opponent_reactions(
        game.position, defs, 0, routes, stay.world, stay.post_counter_eval, nation, config, reference_cost);
    expect(reference.size() == result.size(), "Changed immediate successors");
    for (std::size_t i = 0; i < result.size(); ++i)
        expect(result[i].response == reference[i].response &&
               result[i].post_reaction_eval == reference[i].post_reaction_eval, "Lost the original suffix");

    LocalReplies guard;
    run_plan(next, separate, false, guard, 2);
    auto other = next;
    ++other.player_advance_pressure;
    run_plan(other, view, false, guard, 2);
    other = next;
    other.sectors.back().sim_subfronts.front().advance_momentum_f = -0.0f;
    run_plan(other, view, false, guard, 2);
    other = next;
    ++other.sectors.back().visible_enemies.front().strength;
    run_plan(other, view, false, guard, 2);
}

void test_empty_reaction_proofs(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(24, 6, {26, 44});
    place_city(game, 0, 26, 0, 3, 0, 0);
    place_city(game, 1, 28, 0, 3, 1, 0);
    place_unit(game, 0, 27, 0, 160, 0);
    const auto resident = place_unit(game, 1, 28, 0, 50, 0);
    const auto neighbor = place_unit(game, 1, 29, 0, 40, 0);
    const auto visible = compute_theater_visibility(game.position, defs, 0);
    AbstractSectorState home;
    home.sector = 0;
    home.own_strength = home.enemy_strength = 100;
    home.key_city_tile = home.target_tile = 28;
    home.mission = FrontMission::advance;
    home.intel_confidence = 70;
    home.target_captured = true;
    home.sim_subfronts[0].state.target_tile = home.target_tile;
    home.sim_subfronts[0].target_captured = true;
    home.sim_subfronts[0].state.own_strength = 100;
    AbstractTheaterWorld world;
    world.sectors.push_back(home);
    const auto run = [&](int used, int active, int mode = 0) {
        CandidateDecision current(active, true);
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = 0;
        trial.ai_ablation.operator_trial.reinforcement_mode = mode;
        ReachabilityCache routes(game.position, trial, visible, 4);
        bool cut = false;
        JointSearchConfig config;
        config.max_adversary_responses = 1;
        auto sims = enumerate_and_simulate_opponent_reactions(game.position, trial, 0, routes, world, 0,
                                                              game.position.countries.at(0), config, used, &cut);
        const auto id = sims.empty() ? std::uint64_t{} : sims.front().actor.id;
        return std::tuple{used, cut, id};
    };
    constexpr bool on = CandidateDecision::built;
    expect(run(0, 1) == std::tuple{4, false, UINT64_C(0)}, "Another seat must still pay four attempts");
    expect(run(0, 0) == std::tuple{on ? 1 : 4, false, UINT64_C(0)}, "Only the first proven miss needs a probe");
    expect(run(95, 0) == std::tuple{96, !on, UINT64_C(0)}, "Reject known misses before checking remaining budget");
    expect(run(96, 0) == std::tuple{96, true, UINT64_C(0)}, "Never select an actor before paying");
    // A paid empty selection can survive a change of strength or supply.
    // A change of roster must invalidate it, including a newly visible actor.
    {
        CandidateDecision current(0, true);
        ReachabilityCache routes(game.position, defs, visible, 4);
        auto first = world;
        auto& sector = first.sectors.front();
        sector.mission = FrontMission::defend;
        sector.supply_health = 100;
        JointSearchConfig config;
        config.max_adversary_responses = 1;
        EnemySelections learned(false);
        bool cut = false;
        int spent = 0;
        const auto probe = [&](const AbstractTheaterWorld& w, int start, bool save) {
            cut = false;
            spent = start;
            auto sims = enumerate_and_simulate_opponent_reactions(
                game.position, defs, 0, routes, w, 0, game.position.countries.at(0), config, spent,
                &cut, save ? &learned : nullptr, !save && same_response_roster(first, w) ? &learned : nullptr);
            return sims.empty() ? std::uint64_t{} : sims.front().actor.id;
        };
        expect(!probe(first, 95, true) && spent == 96 && !cut && learned.empty() == !on,
               "A paid, completed miss must be distinguished from a cutoff");
        auto after = first;
        auto& next = after.sectors.front();
        next.own_strength -= 10;
        next.supply_health = 70;
        expect(same_response_roster(first, after) && !probe(after, 96, false) && cut == !on && spent == 96,
               "The same selection must not need a new node after a counter");
        next.interrupted_link_tile = 29;
        expect(!probe(after, 96, false) && cut, "An unknown destination still needs a node");
        next.interrupted_link_tile = -1;
        next.mission = FrontMission::advance;
        next.target_unobserved_prior = 50;
        expect(!probe(after, 96, false) && cut, "A local miss does not cover an inferred contact");
        expect(probe(after, 95, false) == (on ? kSyntheticGhostBit | 28 : 0) && spent == 96,
               "The inferred option needs its own budget after reusing a miss");
        next = sector;
        next.own_strength = 90;
        next.visible_enemies = {{neighbor, 29, 40, 8, false, false, 1, ArmyCategory::infantry, false}};
        expect(!same_response_roster(first, after) && probe(after, 95, false) == neighbor && spent == 96,
               "A new actor on this path cannot be suppressed by an earlier miss");
        auto edited = after;
        ++edited.sectors.front().visible_enemies.front().max_range;
        expect(!same_response_roster(after, edited), "A changed ability invalidates selection evidence");
        next = sector;
        next.lead_enemy_unit_id = resident;
        next.lead_enemy_tile = 28;
        expect(!same_response_roster(first, after), "A changed leader must be considered");
        next = sector;
        ++next.lead_enemy_front;
        expect(!same_response_roster(first, after), "A changed funding partition invalidates selection evidence");
        next = sector;
        ++next.sector;
        expect(!same_response_roster(first, after), "Do not reindex an earlier miss into another sector");
        after.sampled = true;
        next = sector;
        expect(!same_response_roster(first, after), "A new sample is a separate inquiry");
        expect(!probe(first, 96, true) && cut && learned.empty(), "Unpaid work cannot start a proof");
        expect(!probe(first, 96, false) && cut, "Old evidence leaked into a fresh path");
    }
    {
        CandidateDecision current(0, true);
        ReachabilityCache routes(game.position, defs, visible, 4);
        auto sample = world;
        sample.sampled = true;
        auto& sector = sample.sectors.front();
        sector.mission = FrontMission::defend;
        sector.supply_health = 100;
        sector.visible_enemies = {{neighbor, 29, 40, 0, false, true, 1, ArmyCategory::infantry, false}};
        JointSearchConfig config;
        config.max_adversary_responses = 1;
        ResponseFailures failures{routes, 0};
        const auto check = [&](int start, ReachabilityCache& cache) {
            bool cut = false;
            auto sims = enumerate_and_simulate_opponent_reactions(
                game.position, defs, 0, cache, sample, 0, game.position.countries.at(0), config, start,
                &cut, nullptr, nullptr, &failures);
            return std::tuple{start, cut, sims.empty() ? UINT64_C(0) : sims.front().actor.id};
        };
        const auto blocked = std::tuple{96, true, UINT64_C(0)};
        const auto empty = std::tuple{96, false, UINT64_C(0)};
        expect(check(96, routes) == blocked && check(96, routes) == blocked, "A cutoff is not evidence");
        expect(check(95, routes) == empty, "First immobile contact must cost one probe");
        sector.visible_enemies.front().strength += 3;
        expect(check(96, routes) == (on ? empty : blocked), "An identical failed route set consumed another node");
        ReachabilityCache other(game.position, defs, visible, 4);
        expect(check(96, other) == blocked, "A different view has no proof");
        sample.sampled = false;
        expect(check(96, routes) == blocked, "An unsampled world cannot borrow a sampled miss");
        sample.sampled = true;
        ++sector.key_city_tile;
        expect(check(96, routes) == blocked, "Destination changed");
        --sector.key_city_tile;
        sector.visible_enemies.front().movement = 3;
        expect(check(96, routes) == blocked, "A mobile contact needs a fresh query");
        expect(check(95, routes) == std::tuple{96, false, neighbor}, "A newly reachable contact was erased");
        expect(check(96, routes) == blocked, "A successful response still costs a node");
        sector.visible_enemies.front().movement = 0;
        sector.visible_enemies.front().is_virtual = false;
        expect(check(95, routes) == std::tuple{96, false, neighbor}, "An observed contact uses a distinct route");
    }
    if (on) {
        CandidateDecision current(0, true);
        ReachabilityCache routes(game.position, defs, visible, 4);
        auto sample = world;
        sample.sectors.push_back(home);
        int i = 0;
        for (auto& s : sample.sectors) {
            s.sector = i++;
            s.mission = FrontMission::defend;
            s.supply_health = 100;
            s.target_captured = s.sim_subfronts[0].target_captured = false;
            s.sim_subfronts[0].state.enemy_strength = 100;
            s.visible_enemies = {{neighbor + s.sector, 29, 60, 3, false, true, 1, ArmyCategory::infantry, false}};
        }
        LocalReplies parts;
        expect(!parts.begin(sample), "Unsampled worlds cannot donate terminal effects");
        sample.sampled = true;
        expect(parts.begin(sample), "Missing independent local sources");
        const auto& nation = game.position.countries.at(0);
        JointSearchConfig config;
        config.max_adversary_responses = 4;
        int cursor = 0;
        auto prior = enumerate_and_simulate_opponent_reactions(
            game.position, defs, 0, routes, sample, evaluate_abstract_world(sample, defs, 0, nation), nation,
            config, cursor, nullptr, nullptr, nullptr, nullptr, nullptr, &parts);
        expect(prior.size() == 2 && cursor == 2, "Pay for both actions before composing anything");
        const auto& first = prior.at(0);
        std::vector<CounteractionOutcome> alternatives;
        simulate_best_friendly_counteraction(game.position, defs, 0, routes, first, nation, config, cursor, &alternatives);
        auto hold = alternatives.at(0);
        search::TerminalCost receipt;
        const auto different = sample;
        expect(!parts.select(different, first, hold, receipt), "A different draw must not borrow the original");
        auto transfer = first;
        transfer.response.kind = "reinforce_defense";
        expect(!parts.select(sample, transfer, hold, receipt), "Joint transfers need a full continuation");
        auto changed = hold;
        changed.kept_world = false;
        expect(!parts.select(sample, first, changed, receipt), "A tied counter is not proof of unchanged state");
        expect(parts.select(sample, first, hold, receipt), "The actual identity must authorize its own path");
        int full = 0, saved = 0, exhausted = 96;
        expect(!parts.leaf(prior.at(1).response.target_sector, "counterattack", 0, exhausted, 96) && !receipt.hits(),
               "Composing after the logical stop would change the reply menu");
        ReachabilityCache fresh(game.position, defs, visible, 4);
        auto reference = enumerate_and_simulate_opponent_reactions(
            game.position, defs, 0, fresh, hold.world, hold.post_counter_eval, nation, config, full);
        auto leaves = enumerate_and_simulate_opponent_reactions(
            game.position, defs, 0, routes, hold.world, hold.post_counter_eval, nation, config, saved,
            nullptr, nullptr, nullptr, nullptr, nullptr, &parts);
        expect(reference.size() == leaves.size() && receipt.hits() == 1 && saved + 1 == full && saved > 0,
               "Charge the changed block, reuse the paid neighbor exactly once");
        for (std::size_t k = 0; k < reference.size(); ++k) {
            const auto& r = reference[k];
            const auto& z = leaves[k];
            expect(z.response == r.response && z.post_reaction_eval == r.post_reaction_eval &&
                   z.actor.id == r.actor.id && z.actor.tile == r.actor.tile,
                   "Terminal recombination changed an actor, order, pressure or value");
            expect(z.world.sectors.empty() == (r.response.target_sector != first.response.target_sector),
                   "A terminal score must never masquerade as a new successor");
        }
    }
    if (on) {
        CandidateDecision current(0, true);
        ReachabilityCache routes(game.position, defs, visible, 4);
        ResponseFailures failures{routes, 0};
        auto sample = world;
        sample.sampled = true;
        sample.sectors.push_back(home);
        sample.sectors.back().sector = 1;
        JointSearchConfig config;
        config.max_adversary_responses = 1;
        const auto check = [&](int start) {
            bool cut = false;
            int avoided = -1;
            auto sims = enumerate_and_simulate_opponent_reactions(
                game.position, defs, 0, routes, sample, 0, game.position.countries.at(0), config, start,
                &cut, nullptr, nullptr, &failures, &avoided);
            return std::tuple{start, cut, avoided, sims.empty() ? UINT64_C(0) : sims.front().actor.id};
        };
        expect(check(0) == std::tuple{2, false, 0, UINT64_C(0)}, "Expected two paid empty sources");
        expect(check(96) == std::tuple{96, false, 2, UINT64_C(0)}, "Local proofs counted as shared twice");
        sample.sectors.back().visible_enemies = {{neighbor, 29, 40, 8, false, false, 1, ArmyCategory::infantry, false}};
        expect(check(96) == std::tuple{96, true, 1, UINT64_C(0)}, "Unpaid new donor must truncate");
        expect(check(95) == std::tuple{96, true, 1, UINT64_C(0)}, "A visible but unfunded source cannot transfer");
        auto& supply = sample.sectors.back().sim_subfronts[0];
        supply.state.enemy_strength = supply.initial_enemy_strength = 100;
        sample.sectors.back().visible_enemies.front().accounted_front = 0;
        expect(check(95) == std::tuple{96, false, 1, neighbor}, "An empty home does not rule out a new donor");
    }
    auto& s = world.sectors.front();
    s.target_unobserved_prior = 50;
    expect(run(0, 0) == std::tuple{on ? 2 : 4, false, kSyntheticGhostBit | 28},
           "The inferred response still exists and costs one attempt");
    expect(run(95, 0) == std::tuple{96, true, UINT64_C(0)}, "No free inferred response");
    world.sampled = true;
    expect(run(95, 0) == std::tuple{96, !on, UINT64_C(0)}, "A sampled world cannot invent a response");
    world.sampled = false;
    s = home;
    s.own_strength = 300;
    s.enemy_strength = 70;
    expect(run(95, 0, 1) == std::tuple{96, !on, UINT64_C(0)},
           "An arriving-only search with no exclusions also discharges the ordinary check");
    s.lead_enemy_unit_id = resident;
    s.lead_enemy_tile = 28;
    s.lead_enemy_strength = 50;
    expect(run(95, 0, 1) == std::tuple{96, true, UINT64_C(0)},
           "An excluded resident still requires a paid ordinary check");
    expect(run(0, 0, 1) == std::tuple{2, false, resident},
           "No incoming donor does not exclude the resident from a different reaction");
    auto donor = s;
    donor.sector = 1;
    donor.enemy_strength = 100;
    donor.sim_subfronts[0].state.enemy_strength = 100;
    donor.sim_subfronts[0].initial_enemy_strength = 100;
    donor.visible_enemies = {{neighbor, 29, 40, 8, false, false, 1, ArmyCategory::infantry, false}};
    s = home;
    world.sectors.push_back(donor);
    expect(run(0, 0) == std::tuple{on ? 2 : 4, false, on ? neighbor : resident},
           "A different source may send its neighbor even after a local miss and an on-site lead");
    world.sectors.clear();
    for (int i = 0; i < 12; ++i) {
        auto& item = world.sectors.emplace_back(home);
        item.sector = i;
        item.target_captured = false;
        item.sim_subfronts[0].target_captured = false;
        if (i != 11) item.mission = FrontMission::defend;
    }
    expect(run(0, 0) == std::tuple{on ? 12 : 14, false, UINT64_C(0)},
           "Filling the shared table must not lose the current source's evidence");
}

void test_reinforcement_source_and_subfront(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(24, 6, {26, 44});
    place_city(game, 0, 26, 0, 3, 0, 0);
    place_city(game, 1, 44, 0, 3, 1, 0);
    place_unit(game, 0, 27, 0, 160, 0);
    const auto resident = place_unit(game, 1, 28, 0, 50, 0);
    const auto neighbor = place_unit(game, 1, 29, 0, 20, 0);
    const auto visible = compute_theater_visibility(game.position, defs, 0);
    expect(visible.at(28) && visible.at(29), "Both candidate units must be directly observed");
    AbstractTheaterWorld world;
    auto& sector = world.sectors.emplace_back();
    sector.sector = 0;
    sector.own_strength = 300;
    sector.enemy_strength = 70;
    sector.target_tile = 28;
    sector.mission = FrontMission::advance;
    sector.lead_enemy_unit_id = resident;
    sector.lead_enemy_tile = 28;
    sector.lead_enemy_strength = 50;
    sector.subfront_count = 2;
    sector.primary_subfront = 1;
    auto& primary = sector.sim_subfronts[1];
    primary.state.own_strength = 300;
    primary.state.enemy_strength = 70;
    primary.state.target_tile = 28;
    primary.mission = FrontMission::advance;
    primary.p_siege_capture = 0.60f;
    auto& secondary = sector.sim_subfronts[0];
    secondary.state.target_tile = 44;
    sector.visible_enemies = {{resident, 28, 50, 8, false, false, 1, ArmyCategory::infantry, false},
                              {neighbor, 29, 20, 8, false, false, 1, ArmyCategory::infantry, false}};
    expect(defs.ai_ablation.operator_trial.reinforcement_mode == 0, "Reinforcement trials default off");
    const auto simulate = [&](int mode, int seat = 0) {
        auto trial = defs;
        auto& op = trial.ai_ablation.operator_trial;
        op.seat = seat;
        op.reinforcement_mode = mode;
        ReachabilityCache routes(game.position, trial, visible, 4);
        int spent = 0;
        auto reactions = enumerate_and_simulate_opponent_reactions(
            game.position, trial, 0, routes, world, 0, game.position.countries.at(0), {}, spent);
        expect(reactions.size() <= 1 && (reactions.empty() || reactions.front().response.kind == "reinforce_defense"),
               "Fixture must isolate the reinforcement response");
        const auto actor = reactions.empty() ? std::uint64_t{0} : reactions.front().actor.id;
        return std::pair{actor, spent};
    };
    const auto original = simulate(0);
    expect(original.first == resident && original.second == 1 && simulate(3, 1) == original,
           "OFF and a different seat must reproduce the on-target donor");
    expect(simulate(1) == std::pair{neighbor, 1}, "Continue looking for another donor after skipping a resident");
    {
        CandidateDecision active(0, true);
        const auto expected = CandidateDecision::built ? neighbor : resident;
        expect(simulate(0, 1) == std::pair{expected, 1}, "Use the arriving donor on the active enhanced seat");
        CandidateDecision other(1, true);
        expect(simulate(0) == original, "Another seat retains the original reinforcement rules");
    }
    sector.visible_enemies.pop_back();
    sector.visible_enemies.front().is_virtual = true;
    {
        CandidateDecision active(0, true);
        const auto expected = CandidateDecision::built ? UINT64_C(0) : resident;
        expect(simulate(0, 1) == std::pair{expected, 1}, "No second arrival from a real or sampled resident");
    }
    expect(simulate(1) == std::pair{std::uint64_t{0}, 1},
           "A sampled resident cannot reinforce itself, but the failed query is still charged");
    primary.p_siege_capture = 0.31f;
    secondary.target_captured = true;
    sector.target_captured = true;
    expect(simulate(0) == original && simulate(2) == std::pair{std::uint64_t{0}, 0},
           "Secondary capture cannot create a reinforcement query against a different primary objective");
    {
        CandidateDecision active(0, true);
        const auto empty = std::pair{std::uint64_t{0}, 0};
        const auto arriving = std::pair{std::uint64_t{0}, 1};
        const auto expected = CandidateDecision::built ? empty : original;
        expect(simulate(0, 1) == expected, "A success at 44 must not spend a node to reinforce 28");
        secondary.state.target_tile = sector.target_tile;
        expect(simulate(0, 1) == (CandidateDecision::built ? arriving : original),
               "Another front taking the same objective still justifies a query");
        sector.visible_enemies.push_back({neighbor, 29, 20, 8, false, false, 1, ArmyCategory::infantry, false});
        const auto present = CandidateDecision::built ? std::pair{neighbor, 1} : original;
        expect(simulate(0, 1) == present, "Keep a reachable defense at a shared objective");
        std::swap(primary, secondary);
        sector.primary_subfront = 0;
        expect(simulate(0, 1) == present, "Shared objective is independent of front order");
        std::swap(primary, secondary);
        sector.primary_subfront = 1;
        sector.subfront_count = 1;
        sector.primary_subfront = 0;
        secondary.target_captured = false;
        secondary.p_siege_capture = 0.34f;
        primary.target_captured = true;
        expect(simulate(0, 1) == expected, "Unused front storage cannot trigger defense");
        secondary.p_siege_capture = 0.35f;
        expect(simulate(0, 1) == present, "The existing probability threshold is inclusive");
        primary.target_captured = false;
        secondary.state.target_tile = 44;
        secondary.target_captured = true;
        sector.subfront_count = 2;
        sector.primary_subfront = 1;
        sector.visible_enemies.pop_back();
        CandidateDecision other(1, true);
        expect(simulate(0) == original, "Another seat must keep the previous aggregate test");
    }
    primary.target_captured = true;
    expect(simulate(2) == original, "Primary capture remains eligible when its probability is low");
    primary.state.target_tile = 44;
    expect(simulate(2) == std::pair{std::uint64_t{0}, 0}, "Primary objective must match the requested destination");
}

void test_forward_order_equivalence(const CombatDefinitions&) {
    using namespace theater_search;
    SectorCommanderInfluence commander;
    commander.lead_commander_id = 11;
    commander.merit_recognition = 8;
    AbstractTheaterWorld initial;
    auto& s = initial.sectors.emplace_back();
    s.sector = 6;
    s.commander = &commander;
    s.local_funds = {60, 10};
    auto& t = initial.sectors.emplace_back();
    t.sector = 8;
    t.commander = &commander;
    t.local_funds = {60, 10};
    TheaterDirective d;
    d.sector = 6;
    d.mission = FrontMission::defend;
    d.priority = 85;
    d.target = 4847;
    d.budget_floor = {80, 25, 0};
    d.assigned_reserves = {1221, 1257, 1318, 1258};
    auto e = d;
    e.sector = 8;
    e.assigned_reserves.clear();
    e.target = 840;
    std::vector<TheaterDirective> original{d, e};
    const auto test = [&](auto change, bool same) {
        auto other = original;
        change(other);
        expect(other != original && same_forward_orders(initial, original, other) == same &&
                   same_forward_orders(initial, other, original) == same,
               "Forward order equivalence must reflect exactly the inputs used for this view");
    };
    test([](auto& v) { v[0].reserve_departures = {{1221, 6792}, {1257, 6145}}; }, true);
    test([](auto& v) { v[0].reviewed_round = 91; v[1].committed_round = 40; }, true);
    test([](auto& v) { v[0].budget_floor = {60, 10, 4}; }, true);
    test([](auto& v) { v[0].budget_floor.money = 59; }, false);
    test([](auto& v) { v[1].budget_floor.industry = 9; }, false);
    test([](auto& v) { v[0].priority = 59; }, true); // Assigned, full recognition.
    test([](auto& v) { v[1].priority = 60; }, true);
    test([](auto& v) { v[1].priority = 59; }, false);
    test([](auto& v) { v[1].sector = 9; }, false);
    test([](auto& v) { ++v[0].target; }, false);
    test([](auto& v) { v[0].mission = FrontMission::advance; }, false);
    test([](auto& v) { ++v[0].assigned_reserves[2]; }, false);
    test([](auto& v) { std::swap(v[0].assigned_reserves[0], v[0].assigned_reserves[1]); }, false);
    test([](auto& v) { std::swap(v[0], v[1]); }, false);
    test([](auto& v) { v.pop_back(); }, false);
    // A different local balance or commander's record must be taken
    // from the current decision, even for the very same two requests.
    initial.sectors[0].local_funds = {100, 10};
    test([](auto& v) { v[0].budget_floor = {60, 10, 4}; }, false);
    test([](auto& v) { v[0].budget_floor = {81, 25, 0}; }, true);
    commander.merit_recognition = 0;
    test([](auto& v) { v[1].priority = 59; }, true);
    initial.sectors[1].player_owned = true;
    test([](auto& v) { v[1].priority = 59; }, false);
}

void test_funded_support(const CombatDefinitions& defs) {
    using namespace theater_search;
    const auto assess = [&](int seat, int own, int ally, ResourceAmounts balance, int send = 0,
                            bool other_front = false) {
        CandidateDecision scope(seat, true);
        auto s = make_grid_state(12, 6, {24, 29});
        place_city(s, 0, 24, 0, 3);
        place_city(s, 0, 29, 0, 3);
        const auto mover = own ? place_unit(s, 0, 24, 0, own, 0) : std::uint64_t{};
        std::vector<ReserveUnit> pool;
        std::map<std::uint64_t, ReserveUnit> by_id;
        if (send) {
            pool.push_back(ReserveUnit{24, mover, 0, ArmyCategory::infantry, own, 8});
            by_id.emplace(mover, pool.front());
        }
        std::vector<std::uint8_t> visible(s.position.tiles.size(), 1);
        std::vector<SectorData> sectors(2);
        auto& home = sectors[0];
        home.summary.sector = 0;
        home.summary.local_funds = balance;
        home.best_defend_city = 24;
        const int primary = other_front ? 1 : 0;
        home.summary.primary_subfront = primary;
        home.summary.subfront_count = primary + 1;
        auto& sf = home.summary.subfronts[primary];
        sf.key_city_tile = 24;
        sf.city_threatened = true;
        sf.enemy_strength = home.summary.enemy_threat = 384;
        sf.own_strength = home.summary.own_strength = home.land_own_strength = own;
        sf.allied_strength = home.allied_sector_strength = ally;
        if (own > 0) home.subfront_own_unit_ids[primary].emplace_back(mover, own);
        if (other_front) {
            const auto rear = place_unit(s, 0, 60, 0, 70, 0);
            home.subfront_own_unit_ids[0].emplace_back(rear, 70);
            home.summary.subfronts[0].own_strength = 70;
            home.summary.own_strength += 70;
            home.land_own_strength += 70;
        }
        sectors[1].summary.sector = 1;
        sectors[1].summary.local_funds = balance;
        ReachabilityCache routes(s.position, defs, visible, 4);
        auto initial = build_initial_world(s.position, defs, 0, sectors);
        JointCandidate c;
        const ResourceAmounts request{120, 40, 0};
        c.directives.push_back(TheaterDirective{0, FrontMission::defend, 24, 80, request, 2, 2, {}});
        if (send) {
            c.directives.push_back(TheaterDirective{1, FrontMission::defend, 29, 80, request, 2, 2, {mover}});
            if (send < 0) std::swap(c.directives[0], c.directives[1]);
        }
        std::vector<std::string> notes;
        auto world = simulate_friendly_action_on_world(s.position, defs, 2, 0, visible, initial,
                                                      pool, by_id, routes, {}, c.directives,
                                                      c.switch_penalty, notes).first;
        expect(c.directives[0].budget_floor == request, "A forecast cannot reduce the future request");
        const auto& line = world.sectors[0].sim_subfronts[primary];
        return std::array{line.initial_own_strength,
                          world.sectors[1].sim_subfronts[0].initial_own_strength,
                          int(line.p_front_hold <= 0.08f)};
    };
    const ResourceAmounts partial{59, 3, 0};
    expect(assess(1, 0, 0, partial)[0] == 28, "Keep off-seat support unchanged");
    if (!CandidateDecision::built) {
        expect(assess(0, 0, 0, partial)[0] == 28, "Keep the closed control unchanged");
        return;
    }
    expect(assess(0, 0, 0, partial) == std::array{0, 0, 1}, "A budget cannot defend an exposed site alone");
    expect(assess(0, 0, 100, partial)[0] == 0, "An ally cannot turn our funds into our own force");
    expect(assess(0, 0, 0, partial, 0, true)[0] == 0, "Another line in the sector is not the recipient");
    expect(assess(0, 100, 0, partial, 0, true)[0] == 110, "Support follows the primary line");
    expect(assess(0, 100, 0, {})[0] == 100, "Unpaid support credited");
    expect(assess(0, 100, 0, partial)[0] == 110, "Cap each resource separately");
    expect(assess(0, 100, 0, {240, 80, 0})[0] == 128, "Preserve fully backed support");
    const auto sent = assess(0, 100, 0, partial, 1);
    const auto unassisted = assess(0, 100, 0, {}, 1);
    expect(sent[0] == 0 && sent == assess(0, 100, 0, partial, -1), "Apply support after all departures");
    expect(unassisted[1] > 0 && sent[1] == unassisted[1] + 10, "A credited arrival may benefit at destination");
}

void test_order_time_threat(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto s = make_grid_state(12, 6, {24});
    place_city(s, 0, 24, 0, 3);
    place_city(s, 1, 29, 0, 3);
    s.position.countries.at(0).theater_directives[0] =
        TheaterDirective{0, FrontMission::advance, 29, 80, {}, 1, 1, {}};
    std::vector<std::uint8_t> visible(s.position.tiles.size(), 1);
    ReachabilityCache routes(s.position, defs, visible, 4);
    // Before the switch: 115 of our own plus half the strength of 11 allies.
    auto charge = [&](int seat, int prior, bool threatened, int forecast, bool alert) {
        CandidateDecision scope(seat, true);
        std::vector<SectorData> sectors(1);
        auto& sec = sectors[0];
        sec.summary.sector = 0;
        sec.summary.own_strength = sec.summary.subfronts[0].own_strength = 115;
        sec.summary.enemy_threat = sec.summary.subfronts[0].enemy_strength = prior;
        sec.allied_sector_strength = 11;
        sec.best_defend_city = threatened ? 24 : -1;
        auto root = build_initial_world(s.position, defs, 0, sectors);
        auto draw = build_observed_world(root, sectors);
        draw.sampled = true;
        auto& area = draw.sectors[0];
        area.enemy_strength = area.sim_subfronts[0].state.enemy_strength = forecast;
        area.city_threatened = area.sim_subfronts[0].state.city_threatened = alert;
        JointCandidate c;
        c.directives.push_back(TheaterDirective{0, FrontMission::defend, 24, 80, {}, 2, 2, {}});
        std::vector<std::string> notes;
        simulate_friendly_action_on_world(s.position, defs, 2, 0, visible, draw, {}, {}, routes, {},
                                          c.directives, c.switch_penalty, notes);
        return c.switch_penalty;
    };
    const int regular = charge(1, 120, true, 120, true);
    expect(regular > 0 && charge(1, 120, true, 121, true) == 0,
           "Off-seat replay must retain the original waiver");
    if (!CandidateDecision::built) {
        expect(charge(0, 120, true, 121, true) == 0, "Closed build lost the original waiver");
        return;
    }
    for (int forecast : {90, 120, 121, 500}) {
        expect(charge(0, 120, true, forecast, true) == regular, "An exact tie is not an emergency");
        expect(charge(0, 121, true, forecast, true) == 0, "A quiet draw cannot revoke the order-time waiver");
        expect(charge(0, 121, false, forecast, true) == regular, "A simulated alert cannot waive a real cost");
        expect(charge(0, 121, true, forecast, false) == 0, "Keep both parts of the order-time assessment");
    }
}

void test_primary_site_observations(const CombatDefinitions& defs) {
    using namespace theater_joint_detail;
    auto s = make_grid_state(32, 6, {64});
    auto& board = s.position;
    const auto topology = theater_connectivity(board);
    std::vector<std::uint8_t> visible(board.tiles.size(), 1);
    ReachabilityCache routes(board, defs, visible, 4);
    // The ranking over the entire sector and the urgency of the two axes
    // disagree. Moving the second axis must not move the first one's facts.
    for (int swap : {0, 1}) {
        for (int distance : {1, 2, 3, 7, 8}) {
            for (int hidden : {0, 57}) {
                const int a = swap ? 94 : 65;
                const int b = swap ? 65 : 94;
                const int step = swap ? -1 : 1;
                const ScsaTargetSite local{a + step * distance, 100, 20, hidden, distance};
                const ScsaTargetSite general{b - 4 * step, 25, 40, 70 - hidden, 4};
                const std::vector<OwnUnitEntity> units{{a, 0, 11, 120, 120}, {b, 0, 12, 150, 150}};
                std::vector<ScoredTargetEntity> targets{general, local};
                if (swap) std::reverse(targets.begin(), targets.end());
                for (int perspective : {0, 1}) {
                    CandidateDecision decision(perspective, true);
                    SectorData sec;
                    sec.summary.sector = 0;
                    sec.summary.own_units = 2;
                    sec.summary.own_strength = 270;
                    sec.summary.target_tile = general.tile;
                    sec.select_attack(general);
                    populate_sector_scsa_subfronts(board, defs, s.battle, 0, visible, topology->land, topology->sea,
                                                    units, {}, {}, targets, {}, routes, sec);
                    expect(sec.summary.subfront_count == 2 && sec.best_attack_target == local.tile &&
                               sec.summary.target_tile == local.tile, "Need a genuine two-axis change");
                    const auto& facts = CandidateDecision::built && perspective == 0 ? local : general;
                    expect(sec.best_target_distance == facts.min_d && sec.attack_value == facts.value &&
                               sec.target_unobserved_prior == facts.unobserved_prior,
                           "A primary objective must carry its distance, value and hidden-site prior");
                    const std::vector<SectorData> inputs{sec};
                    const auto initial = build_initial_world(board, defs, 0, inputs);
                    const auto& area = initial.sectors.at(0);
                    expect(area.best_attack_target == local.tile && area.best_target_distance == facts.min_d &&
                               area.target_unobserved_prior == facts.unobserved_prior &&
                               area.attack_target_value == facts.value, "The planner must consume the same row");
                }
            }
        }
    }
}

void test_retarget_approach(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto s = make_grid_state(12, 7, {37});
    auto& b = s.position;
    constexpr int origin = 37, old = 40, next = 45;
    place_city(s, 0, origin, 0, 2);
    place_city(s, 1, old, 0, 2);
    place_city(s, 1, next, 0, 2);
    auto& dest = b.tiles[next];
    const std::vector<int> components(b.tiles.size(), 0);
    std::vector<std::uint8_t> seen(b.tiles.size(), 1);
    const auto direct = [&](int from, int target) {
        AbstractSubFront sf;
        sf.target_tile = target;
        sf.anchor_tile = old;
        sf.key_city_tile = origin;
        sf.own_strength = 130;
        sf.enemy_strength = 65;
        compute_subfront_terrain_geometry(b, defs, 0, seen, components, {}, {}, {}, from, old, 2, 0, sf);
        return sf;
    };
    // Independently count the six incoming dry directions. Include bridges
    // on every overlay, partial masks, one-way sea edges and rough terrain.
    for (int sea = 0; sea <= 1; ++sea) {
        dest.terrain_id = sea;
        for (int id : b.grid.neighbors(next)) b.tiles[id].terrain_id = sea;
        for (unsigned mask = 0; mask < 64; ++mask) {
            dest.river_edges = dest.sea_blocked_edges = static_cast<std::uint8_t>(mask);
            dest.bridge_edges = {1, 4, 16};
            int width = 0;
            for (int d = 0; d < 6; ++d) {
                if (!(mask & (1u << d)) || (!sea && d % 2 == 0)) ++width;
            }
            ReachabilityCache routes(b, defs, seen, 4);
            expect(routes.approach(0, origin, next).approach_width == width, "Incoming directions");
        }
    }
    dest.terrain_id = 0;
    for (int id : b.grid.neighbors(next)) b.tiles[id].terrain_id = 0;
    dest.sea_blocked_edges = 0;
    dest.bridge_edges = {1, 0, 0};
    const int one = b.grid.neighbors(next)[0];
    b.tiles[one].movement_cost = 4;
    {
        ReachabilityCache routes(b, defs, seen, 4);
        expect(routes.approach(0, origin, next).approach_width == 0, "A bridge does not remove rough terrain");
    }
    b.tiles[one].movement_cost = 2;
    dest.bridge_edges = {};
    dest.river_edges = 63;
    const auto before = direct(origin, old);
    const auto ref = direct(origin, next);
    expect(before.approach_origin == origin && before.geometry.approach_width == 6 &&
           ref.geometry.approach_width == 0 && ref.geometry.corridor_chokepoint_score > 0,
           "Need distinct orientations");
    {
        ReachabilityCache routes(b, defs, seen, 4);
        const auto a = routes.approach(0, origin, next);
        const auto b0 = routes.approach(0, next, next);
        expect(a.corridor_chokepoint_score > 0 && b0.corridor_chokepoint_score == 0 &&
               a == routes.approach(0, origin, next), "Reused a different origin");
    }
    const auto project = [&](int primary, int acting) {
        CandidateDecision decision(acting, true);
        std::vector<SectorData> sectors(1);
        auto& sec = sectors.front();
        sec.summary.sector = 0;
        sec.summary.subfront_count = 2;
        sec.summary.primary_subfront = primary;
        sec.summary.subfronts = {before, before};
        sec.best_attack_target = old;
        sec.summary.own_strength = 260;
        sec.summary.enemy_threat = 130;
        const auto initial = build_initial_world(b, defs, 0, sectors);
        ReachabilityCache routes(b, defs, seen, 4);
        std::vector<TheaterDirective> orders(1);
        orders[0].mission = FrontMission::advance;
        orders[0].sector = 0;
        orders[0].target = next;
        int penalty = 0;
        std::vector<std::string> notes;
        const auto after = simulate_friendly_action_on_world(b, defs, 2, 0, seen, initial,
                               {}, {}, routes, {}, orders, penalty, notes).first;
        const auto& lines = after.sectors.front().sim_subfronts;
        const auto& changed = lines[primary].state;
        expect(changed.target_tile == next && lines[1-primary].state.target_tile == old &&
               lines[1-primary].state.geometry == before.geometry &&
               initial.sectors.front().sim_subfronts[primary].state.geometry == before.geometry,
               "Retargeting crossed a line or mutated the sample");
        const auto& expected = CandidateDecision::built && acting == 0 ? ref.geometry : before.geometry;
        expect(changed.geometry == expected, "An advance kept the previous corridor or approach");
        return changed.geometry;
    };
    for (int who : {0, 1}) {
        for (int primary : {0, 1}) project(primary, who);
    }
    seen[next] = 0;
    const auto hidden = project(0, 0);
    dest.installation = 0;
    dest.installation_durability = 90;
    expect(project(0, 0) == hidden, "Unobserved work entered the projection");
    seen[next] = 1;
    ReachabilityCache routes(b, defs, seen, 4);
    expect(routes.approach(0, origin, next).corridor_chokepoint_score >
               routes.approach(1, origin, next).corridor_chokepoint_score,
           "Observer identity must separate the responses to a visible work");
}

void test_retarget_site_prior(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto s = make_grid_state(12, 6, {24});
    auto& board = s.position;
    place_city(s, 1, 24, 0, 4);
    place_city(s, 1, 29, 0, 2);
    place_city(s, 0, 35, 0, 3);
    const int old = epistemic_unobserved_site_threat(board.tiles[24]);
    const int next = epistemic_unobserved_site_threat(board.tiles[29]);
    expect(old > 0 && next > 0 && old != next, "Need two distinct public site priors");

    const auto project = [&](int sector_target, int local_target, int destination, int seat, bool seen) {
        CandidateDecision decision(seat, true);
        std::vector<std::uint8_t> visible(board.tiles.size());
        visible.at(destination) = seen ? 1 : 0;
        std::vector<SectorData> sectors(1);
        auto& sec = sectors[0];
        sec.summary.sector = 0;
        sec.summary.subfront_count = 1;
        sec.summary.intel_confidence = 94;
        sec.best_attack_target = sector_target;
        sec.target_unobserved_prior = sector_target == 24 ? old : 0;
        auto& sf = sec.summary.subfronts[0];
        sf.target_tile = local_target;
        sf.intel_confidence = 94;
        sf.own_strength = sec.summary.own_strength = 150;
        sf.enemy_strength = sec.summary.enemy_threat = 80;
        sec.subfront_target_unobserved_prior[0] = local_target == 24 ? old : 0;
        auto initial = build_initial_world(board, defs, 0, sectors);
        ReachabilityCache routes(board, defs, visible, 4);
        JointCandidate plan;
        auto& order = plan.directives.emplace_back();
        order.sector = 0;
        order.mission = FrontMission::advance;
        order.target = destination;
        std::vector<std::string> notes;
        const auto result = simulate_friendly_action_on_world(board, defs, 2, 0, visible, initial,
                                                             {}, {}, routes, {}, plan.directives,
                                                             plan.switch_penalty, notes);
        const auto& area = result.first.sectors[0];
        const auto& line = area.sim_subfronts[0];
        expect(area.target_tile == destination && line.state.target_tile == destination, "Goal mismatch");
        expect(initial.sectors[0].best_attack_target == sector_target &&
                   initial.sectors[0].sim_subfronts[0].state.target_tile == local_target &&
                   initial.sectors[0].target_unobserved_prior == sec.target_unobserved_prior &&
                   initial.sectors[0].sim_subfronts[0].target_unobserved_prior == sec.subfront_target_unobserved_prior[0],
               "Do not rewrite the shared view");
        return std::array{area.target_unobserved_prior, line.target_unobserved_prior,
                          area.intel_confidence, line.state.intel_confidence, result.second};
    };
    const auto original = project(24, 24, 24, 0, false);
    expect(original[0] == old && original[1] == old, "Retain an unchanged unseen objective");
    const auto other = project(24, 24, 29, 1, true);
    expect(other[0] == old && other[1] == old, "Other perspectives retain the control");
    const auto visible = project(24, 24, 29, 0, true);
    if (!CandidateDecision::built) {
        expect(visible == other, "The non-candidate build keeps the prior model");
        return;
    }
    expect(visible[0] == 0 && visible[1] == 0 && visible[2] == 94 && visible[3] == 94,
           "A seen site must not inherit an unseen site's prior or confidence cap");
    const auto hidden = project(24, 24, 29, 0, false);
    expect(hidden[0] == next && hidden[1] == next && hidden[2] == 65 && hidden[3] == 65,
           "Retarget both prior owners even when the sector has observed enemies");
    place_unit(s, 1, 29, 0, 70, 0);
    expect(project(24, 24, 29, 0, false) == hidden, "The new prior must not inspect the unseen garrison");
    const auto own = project(24, 24, 35, 0, false);
    expect(!own[0] && !own[1], "A friendly site supplies no hostile prior");
    const auto plain = project(24, 24, 32, 0, false);
    expect(!plain[0] && !plain[1], "A bare destination supplies no site prior");
    const auto sector = project(24, 32, 32, 0, true);
    const auto line = project(32, 24, 32, 0, true);
    expect(!sector[0] && !sector[1] && !line[0] && !line[1], "Invalidate each level independently");
}

void test_leaders_after_departures(const CombatDefinitions& defs) {
    using namespace theater_search;
    using namespace theater_joint_detail;
    auto game = make_grid_state(12, 5, {24, 34});
    auto& board = game.position;
    place_city(game, 0, 24, 0, 3, 0, 0);
    place_city(game, 0, 34, 0, 3, 0, 0);
    const auto lead = place_unit(game, 0, 25, 0, 138, 0);
    const auto next = place_unit(game, 0, 26, 1, 105, 0);
    const auto last = place_unit(game, 0, 27, 0, 105, 0);
    const auto fort = place_unit(game, 0, 12, 4, 195, 0);
    const std::vector<ReserveUnit> pool{{25, lead, 0, ArmyCategory::infantry, 138, 8},
                                        {26, next, 0, defs.armies.at(1).category, 105, 10},
                                        {27, last, 0, ArmyCategory::infantry, 105, 8}};
    const auto ids = index_reserves(pool);
    const auto before = game;
    auto check = [&](int seat, int destination, std::vector<std::uint64_t> departed,
                     std::uint64_t remaining, int tile) {
        CandidateDecision active(seat, true);
        const auto visible = compute_theater_visibility(board, defs, 0);
        const auto belief = build_theater_belief_state(board, defs, game.battle, 0, visible);
        ReachabilityCache routes(board, defs, visible, 4);
        const auto topology = theater_connectivity(board);
        const auto sectors = build_sector_summaries(board, defs, game.battle, 0, pool, visible, belief, routes, *topology);
        const auto initial = build_initial_world(board, defs, 0, sectors, {topology, &topology->land});
        const auto* source = initial.find(0);
        expect(source && source->lead_own_unit_id == lead && source->land_lead_unit_id == lead,
               "The strongest field unit must lead before the transfer");
        TheaterDirective order;
        order.sector = destination;
        order.target = destination ? 34 : 24;
        order.mission = FrontMission::defend;
        order.assigned_reserves = std::move(departed);
        std::vector<std::string> notes;
        int penalty = 0;
        SimulatedReaction rx;
        rx.world = simulate_friendly_action_on_world(board, defs, 2, 0, visible, initial, pool, ids, routes, {},
                                                     {order}, penalty, notes).first;
        rx.response.target_sector = 0;
        rx.response.kind = "cut_supply";
        auto& home = *rx.world.find(0);
        const bool enabled = CandidateDecision::built && seat == 0;
        const auto actor = enabled ? remaining : lead;
        const int at = enabled ? tile : 25;
        expect(home.lead_own_unit_id == actor && home.land_lead_unit_id == actor &&
                   home.lead_own_tile == at && home.land_lead_tile == at && actor != fort,
               "A departing unit cannot represent a home response, even with nonzero garrison strength");
        expect(source->lead_own_unit_id == lead && source->lead_own_tile == 25,
               "A sibling must see the unchanged decision-time leader");
        home.interrupted_link_tile = 24;
        auto& line = home.sim_subfronts[static_cast<std::size_t>(home.primary_subfront)];
        home.supply_cut = line.supply_cut = true;
        home.supply_health = line.state.supply_health = 35;
        int spent = 0;
        std::vector<CounteractionOutcome> responses;
        simulate_best_friendly_counteraction(board, defs, 0, routes, rx, board.countries.at(0), {}, spent, &responses);
        expect(responses.front().bound_unit_id == actor && responses.front().from_tile == at,
               "Holding with no local mobile unit cannot name a departed one");
        bool repaired = false;
        for (const auto& option : responses) {
            if (option.kind != "restore_link") continue;
            expect(actor && option.bound_unit_id == actor && option.from_tile == at && option.to_tile == 24,
                   "Only the remaining local leader may supply the projected route");
            repaired = true;
        }
        expect(repaired == bool(actor), "A legal replacement must retain its response");
    };
    check(1, 1, {lead, next, last}, 0, -1);
    check(0, 0, {lead}, lead, 25);
    check(0, 1, {next}, lead, 25);
    check(0, 1, {lead}, next, 26);
    check(0, 1, {lead, next}, last, 27);
    check(0, 1, {next, lead}, last, 27);
    check(0, 1, {lead, next, last}, 0, -1);
    expect(game == before, "A reply forecast cannot commit the transfer");
    // A ship may lead a mixed sector while the strongest land unit
    // independently supplies the fallback. Retire just the assigned role.
    if (CandidateDecision::built) {
        CandidateDecision active(0, true);
        board.tiles[13].terrain_id = 1;
        const auto ship = place_unit(game, 0, 13, 3, 165, 0);
        auto mixed = pool;
        mixed.push_back({13, ship, 0, ArmyCategory::navy, 165, 10});
        const auto visible = compute_theater_visibility(board, defs, 0);
        const auto belief = build_theater_belief_state(board, defs, game.battle, 0, visible);
        ReachabilityCache routes(board, defs, visible, 4);
        const auto topology = theater_connectivity(board);
        const auto sectors = build_sector_summaries(board, defs, game.battle, 0, mixed, visible, belief, routes, *topology);
        const auto initial = build_initial_world(board, defs, 0, sectors, {topology, &topology->land});
        expect(initial.find(0)->lead_own_unit_id == ship && initial.find(0)->land_lead_unit_id == lead,
               "A mixed roster has different field and land anchors");
        TheaterDirective order;
        order.sector = 1;
        order.target = 34;
        order.assigned_reserves = {lead};
        std::vector<std::string> notes;
        int penalty = 0;
        const auto after = simulate_friendly_action_on_world(board, defs, 2, 0, visible, initial, mixed,
            index_reserves(mixed), routes, {}, {order}, penalty, notes).first;
        expect(after.find(0)->lead_own_unit_id == ship && after.find(0)->land_lead_unit_id == next &&
                   after.find(0)->land_lead_movement == defs.armies.at(1).movement,
               "Change only the land lead and use the replacement's own mobility");
    }
}

void test_reprice_only_the_routed_change(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(10, 6, {20, 26});
    auto& board = game.position;
    place_city(game, 0, 20, 0, 3, 0, 0);
    const auto uid = place_unit(game, 0, 24, 0, 100, 1);
    const auto visible = compute_theater_visibility(board, defs, 0);
    ReachabilityCache routes(board, defs, visible, 4);
    const int close = 25;
    std::vector<SectorData> sectors(2);
    sectors[0].summary.sector = 0;
    sectors[1].summary.sector = 1;
    const auto test = [&](int seat, int target, int priced, FrontMission current, int index, int cursor) {
        CandidateDecision mode(seat, true);
        SimulatedReaction rx;
        rx.response = OpponentResponse{};
        rx.response.target_sector = 0;
        rx.response.kind = "reinforce_defense";
        rx.world = build_initial_world(board, defs, 0, sectors);
        auto& wing = rx.world.sectors[1];
        wing.lead_own_tile = 24;
        wing.lead_own_unit_id = uid;
        wing.subfront_count = 2;
        wing.primary_subfront = index;
        wing.land_own_strength = 96;
        wing.target_tile = target;
        wing.mission = current;
        wing.order_march_turns = 7;
        wing.order_stalled = true;
        auto& primary = wing.sim_subfronts[index];
        primary.state.target_tile = priced;
        primary.state.own_strength = primary.initial_own_strength = 96;
        primary.state.enemy_strength = primary.initial_enemy_strength = 24;
        primary.state.best_target_distance = 15;
        primary.mission = current;
        // A paid estimate from the preceding time slice. The current
        // strength after settlement is not a fresh attack or new evidence.
        primary.p_siege_capture = current == FrontMission::advance ? .125f : 0.f;
        primary.advance_momentum_f = current == FrontMission::advance ? 1.5f : 0.f;
        sync_sector_totals_from_subfronts(wing);
        const auto before = wing;
        rx.post_reaction_eval = evaluate_abstract_world(rx.world, defs, 0, board.countries.at(0));
        std::vector<CounteractionOutcome> options;
        JointSearchConfig config;
        config.max_node_budget = 96;
        int paid = cursor;
        bool cut = false;
        const auto best = simulate_best_friendly_counteraction(board, defs, 0, routes, rx, board.countries.at(0),
                                                               config, paid, &options, &cut);
        expect(wing == before, "Candidate wrote into its reference");
        if (cursor == 96) {
            expect(cut && options.size() == 1 && paid == cursor, "Missing reply budget cannot be bypassed");
            return;
        }
        expect(!cut && paid == cursor+1 && options.size() == 2, "Keep the attempted option and its cost");
        const auto& p = options[1];
        expect(p.kind == "counter_push" && p.bound_unit_id == uid && p.from_tile == 24 &&
                   p.to_tile == target && p.eta_rounds == routes.route(24, target).turns, "Route changed");
        const auto& resulting = p.world.sectors[1];
        if (CandidateDecision::active(0)) {
            if (target != priced || current == FrontMission::advance) {
                expect(p.kept_world && resulting == before && p.post_counter_eval == rx.post_reaction_eval &&
                           best.kind == "hold_line", "Relabeling or wrong destination changed the paid state");
            } else {
                auto expected = primary;
                expected.mission = FrontMission::advance;
                update_subfront_bayesian(expected, 2, opening_peer_pressure(wing, index, false),
                                         std::max(1, p.eta_rounds), false, false, false);
                expect(!p.kept_world && resulting.sim_subfronts[index] == expected && expected.p_siege_capture > 0 &&
                           resulting.sim_subfronts[1-index] == before.sim_subfronts[1-index],
                       "A fresh, bound local order must use its own measured time");
            }
        } else {
            expect(!p.kept_world && resulting.sim_subfronts[index].mission == FrontMission::advance &&
                       resulting != before, "Retain the old refresh for comparison");
        }
    };
    for (int k : {0, 1}) {
        test(0, close, close, FrontMission::advance, k, 95);
        test(0, 24, -1, FrontMission::defend, k, 0);
        test(0, 24, close, FrontMission::defend, k, 95);
        test(0, close, close, FrontMission::defend, k, 95);
        test(0, close, close, FrontMission::defend, k, 96);
        test(1, 24, close, FrontMission::defend, k, 95);
    }
}

void test_empty_response_and_prior_withdrawal(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(10, 6, {20, 26});
    auto& board = game.position;
    place_city(game, 0, 20, 0, 3, 0, 0);
    const auto local = place_unit(game, 0, 21, 0, 100, 0);
    const auto donor = place_unit(game, 0, 25, 0, 80, 1);
    const auto visible = compute_theater_visibility(board, defs, 0);
    ReachabilityCache routes(board, defs, visible, 4);

    auto options = [&](int seat, int prior, int remaining, bool help, bool cut) {
        CandidateDecision active(seat, true);
        SimulatedReaction rx;
        rx.response.target_sector = 0;
        rx.response.kind = cut ? "cut_supply" : "counterattack";
        rx.post_reaction_eval = 51;
        rx.world.sectors.resize(2);
        auto& home = rx.world.sectors.front();
        home.sector = 0;
        home.lead_own_tile = 21;
        home.lead_own_unit_id = local;
        home.key_city_tile = home.interrupted_link_tile = 20;
        auto& line = home.sim_subfronts[0];
        line.pre_reaction_own_strength = home.pre_reaction_own_strength = prior;
        line.state.own_strength = home.own_strength = remaining;
        line.state.enemy_strength = home.enemy_strength = 1;
        line.state.supply_health = home.supply_health = 32;
        line.supply_cut = home.supply_cut = cut;
        line.state.geometry.depth_fallback_tile = 20;
        line.state.geometry.fallback_corridor_width = 2;
        line.state.geometry.strategic_depth_hexes = 3;
        line.key_city_held = false;
        auto& source = rx.world.sectors.back();
        source.sector = 1;
        if (help) {
            source.best_uncommitted_unit_id = donor;
            source.best_uncommitted_tile = 25;
            source.uncommitted_reserve_strength = source.own_strength = 80;
            source.sim_subfronts[0].initial_own_strength = source.sim_subfronts[0].state.own_strength = 80;
        }
        int paid = 0;
        std::vector<CounteractionOutcome> choices;
        simulate_best_friendly_counteraction(board, defs, 0, routes, rx, board.countries.at(0), {}, paid, &choices);
        expect(choices.front().kind == "hold_line" && choices.front().post_counter_eval == 51 &&
                   choices.front().world.sectors[0].own_strength == remaining,
               "No additional order preserves the original projected state and score");
        return std::pair{paid, std::move(choices)};
    };
    const auto [spent, withdrawn] = options(0, 100, 0, true, false);
    const auto& hold = withdrawn.front();
    if (CandidateDecision::built) {
        expect(hold.bound_unit_id == 0 && hold.from_tile == -1 && hold.to_tile == -1,
               "A zero-strength projected hold cannot certify a next unit or route");
        expect(spent == 2 && withdrawn.size() == 3 && withdrawn[1].kind == "counter_reinforce" &&
                   withdrawn[1].bound_unit_id == donor && withdrawn[2].kind == "depth_fallback" &&
                   withdrawn[2].bound_unit_id == local && withdrawn[2].world.find(0)->own_strength > 0,
               "Retain the external donor and the earlier withdrawal despite projected losses");
        const auto [empty_cost, empty] = options(0, 0, 0, false, true);
        expect(empty_cost == 0 && empty.size() == 1 && !empty.front().bound_unit_id,
               "An absent force can neither withdraw nor reopen a link against a single point of pressure");
    } else {
        expect(hold.bound_unit_id == local, "The closed build preserves the original prediction");
    }
    expect(options(1, 100, 0, false, false).second.front().bound_unit_id == local &&
               options(0, 100, 1, false, true).second.front().bound_unit_id == local,
           "Other seats and positive local strength preserve the original representative");
}

void test_restore_supply_local_strength(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(10, 6, {20, 26});
    auto& board = game.position;
    place_city(game, 0, 20, 0, 3, 0, 0);
    const auto unit = place_unit(game, 0, 21, 0, 100, 0);
    const auto visible = compute_theater_visibility(board, defs, 0);
    ReachabilityCache routes(board, defs, visible, 4);
    std::vector<SectorData> sectors(1);
    auto& src = sectors.front();
    src.summary.sector = 0;
    src.summary.own_strength = 100;
    src.summary.subfront_count = 1;
    src.summary.subfronts[0].own_strength = 100;
    src.subfront_own_unit_ids[0].emplace_back(unit, 100);
    src.leaders.field = {unit, 21, 2, 100};
    auto check = [&](int seat, int own, int foe, int mobile, int cursor, bool expect_option, bool repaired) {
        CandidateDecision active(seat, true);
        SimulatedReaction rx;
        rx.response.target_sector = 0;
        rx.response.kind = "cut_supply";
        rx.world = build_initial_world(board, defs, 0, sectors);
        auto& sec = rx.world.sectors.front();
        sec.interrupted_link_tile = 20;
        auto& primary = sec.sim_subfronts[0];
        primary.supply_cut = sec.supply_cut = true;
        primary.state.own_strength = sec.own_strength = own;
        primary.state.enemy_strength = sec.enemy_strength = foe;
        primary.state.supply_health = sec.supply_health = 25;
        sec.uncommitted_reserve_strength = mobile;
        if (mobile) sec.uncommitted_reserves.push_back(SectorActor{unit, 21, mobile, 4});
        JointSearchConfig config;
        config.max_node_budget = 96;
        int paid = cursor;
        bool truncated = false;
        std::vector<CounteractionOutcome> options;
        simulate_best_friendly_counteraction(board, defs, 0, routes, rx, board.countries.at(0), config, paid,
                                            &options, &truncated);
        const bool insufficient = seat == 0 && CandidateDecision::built && own < foe / 2;
        expect(paid == (insufficient ? cursor : 96) && truncated == (!insufficient && cursor == 96),
               "Only an affordable local response requires an attempted query");
        expect(sec.supply_cut && sec.supply_health == 25, "Counteraction changed its source");
        expect(options.front().kind == "hold_line" && options.front().world.sectors[0].supply_cut,
               "The unchanged position must remain a choice");
        expect(options.size() == (expect_option ? 2U : 1U),
               "A failed local payment must not submit a second hold as a restored route");
        if (expect_option) {
            const auto& option = options.back();
            const auto& after = option.world.sectors.front();
            expect(option.kind == "restore_link" && option.bound_unit_id == unit &&
                       after.supply_cut == !repaired && after.supply_health == (repaired ? 47 : 25),
                   "Use the actual local force, with the original threshold and recovery");
        }
    };
    // Original roster 100, projected remaining 40, and 100 still tagged as mobile.
    const bool old = !CandidateDecision::built;
    check(0, 40, 101, 100, 95, old, old);
    check(0, 40, 101, 0, 95, old, false);
    check(0, 40, 101, 100, 96, false, false);
    check(0, 50, 101, 100, 95, true, true);
    check(0, 50, 101, 0, 95, true, true);
    check(0, 50, 101, 0, 96, false, false);
    check(1, 40, 101, 100, 95, true, true);
    check(1, 40, 101, 0, 95, true, false);
}

void test_restore_supply_probe_budget(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(40, 3, {0, 38});
    auto& b = game.position;
    for (int row = 0; row < 3; ++row) b.tiles[row * 40 + 2].active = false;
    place_city(game, 0, 0, 0, 3, 0, 0);
    const auto near_id = place_unit(game, 0, 1, 0, 100, 0);
    place_unit(game, 0, 5, 0, 100, 0);
    place_unit(game, 0, 30, 0, 100, 0);
    const auto sight = compute_theater_visibility(b, defs, 0);
    ReachabilityCache paths(b, defs, sight, 4);
    expect(paths.beyond_march_radius(30, 0) && !paths.beyond_march_radius(5, 0) &&
               paths.route(5, 0).turns == 99, "Need both a static distance proof and a blocked in-range source");
    auto probe = [&](int seat, int leader, int fallback, int start, bool excluded, bool offered) {
        CandidateDecision active(seat, true);
        SimulatedReaction rx;
        rx.response.target_sector = 0;
        rx.response.kind = "cut_supply";
        auto& sec = rx.world.sectors.emplace_back();
        sec.sector = sec.interrupted_link_tile = 0;
        sec.lead_own_tile = leader;
        sec.land_lead_tile = fallback;
        if (leader >= 0) sec.lead_own_unit_id = b.tiles[leader].unit->identity;
        if (fallback >= 0) sec.land_lead_unit_id = b.tiles[fallback].unit->identity;
        auto& line = sec.sim_subfronts.front();
        sec.supply_cut = line.supply_cut = true;
        sec.supply_health = line.state.supply_health = 40;
        sec.own_strength = line.state.own_strength = 100;
        sec.enemy_strength = line.state.enemy_strength = 100;
        JointSearchConfig limits;
        limits.max_node_budget = 96;
        std::vector<CounteractionOutcome> options;
        bool cut = false;
        int cursor = start;
        simulate_best_friendly_counteraction(b, defs, 0, paths, rx, b.countries.at(0), limits, cursor, &options, &cut);
        expect(cursor == (excluded ? start : 96) && cut == (!excluded && start == 96),
               "Only a proven absence of local action can skip the query");
        expect(options.size() == (offered ? 2U : 1U), "Local route eligibility changed");
        if (offered)
            expect(options.back().kind == "restore_link" && options.back().bound_unit_id == near_id,
                   "A remote leader cannot hide another allowed local source");
    };
    const bool on = CandidateDecision::built;
    probe(0, 30, 30, 95, on, false);
    probe(0, 30, -1, 96, on, false);
    probe(0, -1, -1, 95, on, false);
    probe(0, 30, 1, 95, false, true);
    probe(0, -1, 1, 95, false, true);
    probe(0, 1, 30, 95, false, true);
    probe(0, 30, 5, 95, false, false);
    probe(0, 5, -1, 96, false, false);
    probe(1, 30, -1, 95, false, false);
}

void test_site_bound_signals(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(32, 6, {65, 95});
    auto& board = game.position;
    place_city(game, 0, 65, 0, 3, 0, 0);
    place_city(game, 0, 91, 0, 3, 0, 0);
    const auto guard = place_unit(game, 0, 66, 0, 100, 0);
    const auto reserve = place_unit(game, 0, 89, 0, 100, 1);
    const auto foe = place_unit(game, 1, 68, 0, 110, 0);
    board.geographic_sectors[67] = 1;
    const auto view = compute_theater_visibility(board, defs, 0);
    const auto& me = board.countries.at(0);
    ReachabilityCache routes(board, defs, view, 4);
    std::vector<SectorData> data(2);
    auto& source = data[0];
    auto& dst = data[1];
    source.summary.sector = 0;
    source.summary.own_strength = source.land_own_strength = 100;
    source.summary.subfronts[0].own_strength = 100;
    source.subfront_own_unit_ids[0].emplace_back(guard, 100);
    source.leaders.field = {guard, 66, 8, 100};
    dst.summary.sector = 1;
    dst.summary.key_city = 91;
    dst.approaching_strength = 100;
    dst.approach_site = {94, 30};
    expect(routes.reserve_arrival_turns(66, 91) == 99 || routes.reserve_arrival_turns(66, 91) > 2,
           "Distant control must exceed the relief deadline");
    // A force assigned to the neighbouring theater can get to its actual
    // destination promptly, but not to every city of that theater.
    expect(routes.reserve_arrival_turns(66, 67) == 1 && routes.beyond_march_radius(66, 94, 2),
           "Separate assignment ETA from timely protection of a different site");
    for (int seat : {0, 1}) {
        CandidateDecision decision(seat, true);
        const bool enabled = CandidateDecision::built && seat == 0;
        const auto initial = build_initial_world(board, defs, 0, data);
        const auto score = evaluate_abstract_world(initial, defs, 0, me);
        auto changed = initial;
        auto& other = changed.sectors[1];
        if (enabled) expect(other.approach_site == dst.approach_site, "Pressure lost its original site");
        other.key_city_value += 10;
        const int change = evaluate_abstract_world(changed, defs, 0, me) - score;
        expect(change == (enabled ? 0 : -10), "A new command anchor cannot reprice an old approach");
        changed = initial;
        if (enabled) {
            changed.sectors[1].approach_site.value += 10;
            expect(evaluate_abstract_world(changed, defs, 0, me) == score - 10,
                   "The original threatened city sets the stakes");
        }
        const ReserveUnit unit{66, guard, 0, ArmyCategory::infantry, 100, 8};
        JointCandidate c;
        auto& order = c.directives.emplace_back();
        order.sector = 1;
        order.target = 67;
        order.mission = FrontMission::defend;
        order.assigned_reserves.push_back(guard);
        const auto assess = [&](const AbstractTheaterWorld& before) {
            std::vector<std::string> notes;
            int penalty = 0;
            return simulate_friendly_action_on_world(board, defs, 1, 0, view, before, {unit}, {{guard, unit}},
                                          routes, {}, c.directives, penalty, notes).first;
        };
        const auto after = assess(initial);
        expect(after.sectors[1].relief_strength == (enabled ? 0 : 100) &&
                   after.sectors[1].committed_in_strength == 100 && after.sectors[0].home_thinned_amount == 100,
               "Relief exclusion must not cancel the actual commitment or its source cost");
        changed.sectors[1].approach_site.tile = 67;
        expect(assess(changed).sectors[1].relief_strength == 100, "Same-site cover survives");
        if (enabled) {
            changed.sectors[1].approach_site.tile = 74;
            expect(routes.beyond_march_radius(66, 74, 1) && !routes.beyond_march_radius(66, 74, 2) &&
                       assess(changed).sectors[1].relief_strength == 86,
                   "One-turn credit cannot cover a site beyond the first deadline");
        }
    }

    const auto parts = partition_sector_scsa_subfronts(
        board, defs, game.battle, 0, view, compute_dry_land_components(board), {0, 100, false, true, 65},
        {{66, 0, guard, 100, 100}, {89, 0, reserve, 100, 100}},
        {{65, 0, 20}, {91, 0, 100}}, {}, {{92, 100, 100}}, {});
    expect(parts.subfront_count == 2 && parts.interrupted_link_front >= 0 &&
               parts.subfronts[static_cast<std::size_t>(parts.interrupted_link_front)].suggested_mission ==
                   FrontMission::restore_supply, "Recover link ownership from the accepted partition");
    data.resize(1);
    source.has_interrupted_link = true;
    source.interrupted_link_tile = 65;
    source.summary.subfront_count = 2;
    source.summary.own_strength = 200;
    source.summary.enemy_threat = 110;
    source.lead_enemy_tile = 68;
    source.lead_enemy_unit_id = foe;
    source.lead_enemy_strength = 110;
    for (auto& line : source.summary.subfronts) {
        line.own_strength = 100;
        line.enemy_strength = 55;
        line.supply_health = 25;
    }
    for (int owner : {0, 1}) {
        for (int seat : {0, 1}) {
            CandidateDecision decision(seat, true);
            const bool enabled = CandidateDecision::built && seat == 0;
            source.interrupted_link_front = owner;
            source.summary.primary_subfront = 1 - owner;
            const auto linked = static_cast<std::size_t>(enabled ? owner : 1 - owner);
            const auto initial = build_initial_world(board, defs, 0, data);
            const auto& start = initial.sectors[0];
            expect(start.sim_subfronts[linked].supply_cut && !start.sim_subfronts[1 - linked].supply_cut,
                   "Supply discontinuity must not follow a change in command priority");
            JointCandidate c;
            auto& order = c.directives.emplace_back();
            order.sector = 0;
            order.mission = FrontMission::restore_supply;
            for (int at : {65, 91}) {
                order.target = at;
                std::vector<std::string> notes;
                int penalty = 0;
                const auto [after, value] = simulate_friendly_action_on_world(
                    board, defs, 1, 0, view, initial, {}, {}, routes, {}, c.directives, penalty, notes);
                (void)value;
                const bool open = !enabled || at == 65;
                const auto& next = after.sectors[0];
                expect(next.supply_cut != open && next.sim_subfronts[linked].state.supply_health == (open ? 53 : 25) &&
                           next.sim_subfronts[1 - linked].state.supply_health == 25,
                       "Reconnecting another destination cannot resolve the recorded link");
            }
            SimulatedReaction rx;
            rx.world = initial;
            rx.response.kind = "cut_supply";
            rx.response.target_sector = 0;
            int paid = 95;
            std::vector<CounteractionOutcome> options;
            simulate_best_friendly_counteraction(board, defs, 0, routes, rx, me, {}, paid, &options);
            expect(paid == 96 && options.size() >= 2 && options[1].kind == "restore_link",
                   "Preserve opportunity and charge for a responsive restoration");
            const auto& next = options[1].world.sectors[0];
            expect(!next.supply_cut && next.sim_subfronts[linked].state.supply_health == 47 &&
                       next.sim_subfronts[1 - linked].state.supply_health == 25 && start.supply_cut,
                   "A paid response must restore the same link and leave the parent intact");
            auto open = initial;
            auto& sector = open.sectors[0];
            sector.supply_cut = sector.sim_subfronts[linked].supply_cut = false;
            sector.supply_health = 25;
            int probes = 0;
            const auto replies = enumerate_and_simulate_opponent_reactions(
                board, defs, 0, routes, open, evaluate_abstract_world(open, defs, 0, me), me, {}, probes);
            const auto cut = std::find_if(replies.begin(), replies.end(), [](const auto& r) {
                return r.response.kind == "cut_supply";
            });
            expect(cut != replies.end() && probes <= 96, "The observed link must admit a modeled reply");
            const auto& hit = cut->world.sectors[0];
            expect(hit.sim_subfronts[linked].supply_cut && hit.sim_subfronts[linked].state.supply_health < 25 &&
                       !hit.sim_subfronts[1 - linked].supply_cut && hit.sim_subfronts[1 - linked].state.supply_health == 25,
                   "Response and counterresponse belong to one partition");
        }
    }
}

void test_capacity_by_membership(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(26, 8, {54});
    auto& board = game.position;
    const auto moving = place_unit(game, 0, 54, 0, 127, 0);
    const auto visible = compute_theater_visibility(board, defs, 0);
    auto run = [&](int seat, bool transfer, bool land, int target, bool swap, int extra) {
        CandidateDecision decision(seat, true);
        const auto primary = static_cast<std::size_t>(swap);
        const auto origin = transfer ? 1 - primary : primary;
        std::vector<SectorData> sectors(1);
        auto& s = sectors[0];
        s.summary.sector = 0;
        s.summary.subfront_count = 2;
        s.summary.primary_subfront = static_cast<int>(primary);
        s.summary.own_strength = 127 + extra;
        s.land_own_strength = land ? 127 : 0;
        s.summary.local_funds = {120, 40, 0};
        auto& source = s.summary.subfronts[origin];
        source.own_units = 1;
        source.own_strength = 127;
        s.subfront_own_unit_ids[origin].emplace_back(moving, 127);
        const auto initial = build_initial_world(board, defs, 0, sectors);
        std::map<std::uint64_t, ReserveUnit> index;
        std::vector<ReserveUnit> reserves;
        JointCandidate c;
        auto& order = c.directives.emplace_back();
        order.sector = 0;
        order.mission = FrontMission::advance;
        order.target = target;
        order.priority = 50;
        order.budget_floor = s.summary.local_funds;
        if (land) {
            const ReserveUnit unit{54, moving, 0, ArmyCategory::infantry, 127, 4};
            reserves.push_back(unit);
            index.emplace(moving, unit);
            order.assigned_reserves.push_back(moving);
        }
        std::vector<std::string> notes;
        ReachabilityCache routes(board, defs, visible, 4);
        const auto eta = routes.reserve_arrival_turns(54, target);
        const auto [w, score] = simulate_friendly_action_on_world(board, defs, 1, 0, visible, initial,
                                                   reserves, index, routes, {}, c.directives, c.switch_penalty, notes);
        (void)score;
        const auto& sec = w.sectors[0];
        const auto p = sec.sim_subfronts[primary].initial_own_strength;
        if (land && transfer) {
            expect(eta > 1 && eta < 99, "Need a delayed but reachable internal assignment");
            const auto arrival = algorithms::ArrivalValue{99, 40, 55, 14}(127, eta);
            expect(sec.land_own_strength == arrival && p == arrival + 28 &&
                       sec.sim_subfronts[origin].initial_own_strength == 0,
                   "A contribution lost in transit cannot remain in a subset or be replaced by funding");
        } else if (land) {
            expect(sec.land_own_strength == 127 && p > 127 + 28,
                   "Coordination improves readiness without adding a member");
        } else {
            const bool enabled = CandidateDecision::built && seat == 0;
            expect(sec.land_own_strength == (enabled ? 0 : 28) && p == 155,
                   "A funded static formation does not confer mobile eligibility");
            expect(sec.order_naval_barrier == enabled, "The policy must consume the corrected eligibility");
        }
    };
    for (const bool swap : {false, true}) {
        run(0, false, false, 62, swap, 0);
        run(1, false, false, 62, swap, 0);
        if (CandidateDecision::built) {
            run(0, true, true, 62, swap, 0);
            run(0, true, true, 62, swap, 19);
            run(0, false, true, 55, swap, 0);
        }
    }
}

void test_friendly_reserve_accounting(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(24, 6, {24, 44});
    auto& board = game.position;
    place_city(game, 0, 24, 0, 3, 0, 0);
    place_city(game, 0, 44, 0, 3, 0, 0);
    const auto left = place_unit(game, 0, 28, 0, 300, 0);
    const auto mover = place_unit(game, 0, 35, 0, 100, 0);
    const auto right = place_unit(game, 0, 44, 0, 40, 0);
    const auto visible = compute_theater_visibility(board, defs, 0);
    const auto parts = partition_sector_scsa_subfronts(
        board, defs, game.battle, 0, visible, compute_dry_land_components(board), {0},
        {{28, 0, left, 300, 300}, {35, 0, mover, 100, 160}, {44, 0, right, 40, 160}},
        {{24, 0, 20}, {44, 0, 100}}, {}, {{45, 100, 100}}, {});
    std::vector<SectorData> sectors(2);
    auto& source = sectors[0];
    source.summary.sector = 0;
    source.summary.subfront_count = parts.subfront_count;
    source.summary.subfronts = parts.subfronts;
    source.subfront_own_unit_ids = parts.own_unit_ids;
    source.summary.own_strength = source.land_own_strength = 440;
    sectors[1].summary.sector = 1;
    const ReserveUnit unit{35, mover, 0, ArmyCategory::infantry, 100, 8};
    expect(parts.subfront_count == 2 && parts.subfronts[0].own_strength == 400 &&
               parts.subfronts[1].own_strength == 40 &&
               board.grid.distance(35, parts.subfronts[1].anchor_tile) <
                   board.grid.distance(35, parts.subfronts[0].anchor_tile),
           "The final anchor differs from the original cluster for the 100-strength reserve");
    const auto send = [&](int mode, int seat = 0, int destination = 1) {
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = seat;
        trial.ai_ablation.operator_trial.reinforcement_mode = mode;
        auto initial = build_initial_world(board, trial, 0, sectors);
        ReachabilityCache routes(board, trial, visible, 4);
        JointCandidate plan;
        auto& order = plan.directives.emplace_back();
        order.sector = destination;
        order.target = 36;
        order.mission = FrontMission::defend;
        order.assigned_reserves.push_back(mover);
        std::vector<std::string> notes;
        auto result = simulate_friendly_action_on_world(board, trial, 1, 0, visible, initial,
                                                        {unit}, {{mover, unit}}, routes, {}, plan.directives,
                                                        plan.switch_penalty, notes);
        const auto& lines = result.first.sectors[0].sim_subfronts;
        return std::array{lines[0].initial_own_strength, lines[1].initial_own_strength,
                          result.first.sectors[1].sim_subfronts[0].initial_own_strength};
    };
    const auto counter = [&](int mode, int remaining, int seat = 0, int power = 100, bool backup = false) {
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = seat;
        trial.ai_ablation.operator_trial.reinforcement_mode = mode;
        SimulatedReaction reaction;
        reaction.response.target_sector = 1;
        reaction.world = build_initial_world(board, trial, 0, sectors);
        auto& donor = reaction.world.sectors[0];
        auto& front = donor.sim_subfronts[0];
        front.state.own_strength = remaining;
        front.initial_own_strength = 100;
        donor.own_strength = remaining + 40;
        donor.uncommitted_reserve_strength = power;
        donor.best_uncommitted_tile = 35;
        donor.best_uncommitted_unit_id = mover;
        if (backup)
            donor.uncommitted_reserves.push_back(SectorActor{right, 44, 40, 8});
        reaction.world.sectors[1].target_tile = 36;
        ReachabilityCache routes(board, trial, visible, 4);
        std::vector<CounteractionOutcome> options;
        int spent = 0;
        simulate_best_friendly_counteraction(board, trial, 0, routes, reaction, board.countries.at(0), {}, spent,
                                             &options);
        for (const auto& option : options) {
            if (option.kind != "counter_reinforce") continue;
            const auto& from = option.world.sectors[0];
            const auto& dest = option.world.sectors[1].sim_subfronts[0];
            return std::array{donor.own_strength - from.own_strength, dest.state.own_strength,
                              front.initial_own_strength - from.sim_subfronts[0].initial_own_strength +
                                  donor.sim_subfronts[1].initial_own_strength -
                                  from.sim_subfronts[1].initial_own_strength,
                              dest.initial_own_strength};
        }
        return std::array<int, 4>{};
    };
    const auto old = send(0);
    expect(old == send(16, 1) && old == send(32), "Only the selected seat and ply may change");
    expect(send(16) == std::array{300, 40, 100}, "Debit the line that actually contributed this reserve");
    source.summary.primary_subfront = 1;
    expect(send(16, 0, 0) == std::array{300, 140, 0}, "Intra-sector transfers use the same source ledger");
    source.summary.primary_subfront = 0;
    expect(counter(32, 100) == std::array{100, 78, 100, 78}, "Keep the original one-turn arrival discount");
    expect(counter(32, 20) == std::array{20, 15, 20, 15}, "Only the surviving strength of that line can depart");
    expect(counter(32, 20, 1) == counter(0, 20) && counter(16, 20) == counter(0, 20),
           "Countermarch accounting is independent of the opening allocation");
    // Even when the anchor is correct, losses can deplete the original formation.
    source.summary.subfronts[0].anchor_tile = 35;
    expect(counter(32, 20) == std::array{20, 15, 20, 15} && counter(32, 20, 0, 10) == std::array{10, 7, 10, 7},
           "Neither a different front nor the uncommitted pool can be overdrawn");
    expect(counter(32, 0) == std::array<int, 4>{} && counter(32, 1) == std::array<int, 4>{},
           "A zero arrival cannot improve flank cover");
    const auto fallback = counter(32, 0, 0, 40, true);
    expect(fallback[0] == 40 && fallback[1] > 0 && fallback[2] == 40 && fallback[3] == fallback[1],
           "An exhausted first donor must leave the reachable reserve eligible");
    source.subfront_own_unit_ids[0] = {{left, 300}};
    expect(counter(32, 20) == std::array<int, 4>{} && send(16) == std::array{400, 40, 0},
           "Forces outside the represented fronts cannot be charged against an arbitrary line");
    source.subfront_own_unit_ids = {};
    source.summary.own_units = 1;
    source.summary.subfronts[0].own_strength = 0;
    source.summary.subfronts[1].own_strength = 0;
    expect(send(16) == std::array{0, 0, 0},
           "An empty partition cannot supply a transfer from outside its two represented landmasses");
}

void test_reinforcement_debit_and_counter_budget(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto game = make_grid_state(24, 6, {26, 44});
    place_city(game, 0, 26, 0, 3, 0, 0);
    place_city(game, 1, 44, 0, 3, 1, 0);
    place_unit(game, 0, 27, 0, 160, 0);
    const auto resident = place_unit(game, 1, 28, 0, 70, 0);
    const auto neighbor = place_unit(game, 1, 29, 0, 100, 1);
    const auto visible = compute_theater_visibility(game.position, defs, 0);
    expect(visible.at(28) && visible.at(29), "Both donors must be on the visible board");
    AbstractTheaterWorld post;
    post.sectors.resize(2);
    auto& dst = post.sectors[0];
    dst.sector = 0;
    dst.mission = FrontMission::advance;
    dst.target_tile = 28;
    dst.own_strength = 300;
    dst.enemy_strength = 70;
    dst.lead_enemy_unit_id = resident;
    dst.lead_enemy_tile = 28;
    dst.lead_enemy_strength = 70;
    auto& target = dst.sim_subfronts[0];
    target.state.own_strength = target.initial_own_strength = 300;
    target.state.enemy_strength = 70;
    target.initial_enemy_strength = 79;
    target.state.target_tile = 28;
    target.mission = FrontMission::advance;
    target.p_siege_capture = 0.60f;
    auto& donor = post.sectors[1];
    donor.sector = 1;
    donor.subfront_count = 2;
    donor.primary_subfront = 0;
    donor.enemy_strength = 120;
    donor.lead_enemy_unit_id = neighbor;
    donor.lead_enemy_tile = 29;
    donor.lead_enemy_strength = 100;
    auto& distant = donor.sim_subfronts[0];
    distant.state.anchor_tile = 44;
    distant.state.enemy_strength = distant.initial_enemy_strength = 20;
    auto& nearby = donor.sim_subfronts[1];
    nearby.state.anchor_tile = 29;
    nearby.state.enemy_strength = 100;
    nearby.initial_enemy_strength = 111;
    const auto react = [&](int mode, int seat = 0) {
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = seat;
        trial.ai_ablation.operator_trial.reinforcement_mode = mode;
        ReachabilityCache routes(game.position, trial, visible, 4);
        int spent = 0;
        auto replies = enumerate_and_simulate_opponent_reactions(
            game.position, trial, 0, routes, post, 0, game.position.countries.at(0), {}, spent);
        expect(replies.size() == 1 && replies[0].response.kind == "reinforce_defense" &&
                   replies[0].actor.id == neighbor && replies[0].actor.eta <= 1,
               "The same neighboring donor must be used in both arms");
        return replies[0];
    };
    const auto before = react(0);
    const auto after = react(4);
    const auto& sent = after.world.sectors[1];
    const auto& received = after.world.sectors[0].sim_subfronts[0];
    expect(before.world.sectors[1].enemy_strength == react(4, 1).world.sectors[1].enemy_strength,
           "Non-trial seats must use the original transfer");
    expect(sent.enemy_strength == 20 && sent.sim_subfronts[0].state.enemy_strength == 20 &&
               sent.sim_subfronts[1].state.enemy_strength == 0 && received.state.enemy_strength == 170,
           "The moving donor must debit its own subfront, without creating enemy strength");
    expect(sent.sim_subfronts[1].initial_enemy_strength == 11 && received.initial_enemy_strength == 179,
           "Previous casualties must survive a transfer without counting the donor as new losses");
    {
        CandidateDecision active(0, true);
        const auto ordinary = react(0, 1);
        const auto& expected = CandidateDecision::built ? after.world : before.world;
        expect(ordinary.world.sectors[1].enemy_strength == expected.sectors[1].enemy_strength &&
                   ordinary.world.sectors[0].sim_subfronts[0].initial_enemy_strength ==
                       expected.sectors[0].sim_subfronts[0].initial_enemy_strength,
               "Bind the enhanced transfer to the acting country without an explicit seat");
    }
    nearby.state.enemy_strength = 63;
    donor.enemy_strength = 83;
    const auto partial = react(4);
    expect(partial.world.sectors[1].enemy_strength == 20 && partial.world.sectors[0].enemy_strength == 133,
           "A depleted donor cannot borrow the other subfront's strength");

    // SCSA membership must take precedence over the closest final anchor.
    donor.lead_enemy_front = 0;
    const auto recorded = react(4);
    expect(recorded.world.sectors[1].sim_subfronts[0].state.enemy_strength == 0 &&
               recorded.world.sectors[0].enemy_strength == 90, "Respect the original visible-force ledger");
    donor.lead_enemy_front = 1;
    nearby.initial_enemy_strength = 47;
    const auto limited = react(4);
    const auto& left = limited.world.sectors[1].sim_subfronts[1];
    const auto& right = limited.world.sectors[0].sim_subfronts[0];
    expect(left.state.enemy_strength == 16 && left.initial_enemy_strength == 0 &&
               right.state.enemy_strength == 117 && right.initial_enemy_strength == 126,
           "A local bonus cannot be carried as an unrecorded reinforcement");
    nearby.initial_enemy_strength = 111;
    target.initial_enemy_strength = std::numeric_limits<int>::max();
    auto capped_defs = defs;
    capped_defs.ai_ablation.operator_trial.seat = 0;
    capped_defs.ai_ablation.operator_trial.reinforcement_mode = 5;
    ReachabilityCache cap_routes(game.position, capped_defs, visible, 4);
    int calls = 0;
    const auto capped = enumerate_and_simulate_opponent_reactions(
        game.position, capped_defs, 0, cap_routes, post, 0, game.position.countries.at(0), {}, calls);
    expect(capped.empty() && calls > 0, "Zero transfer must not produce a damaging reinforcement");
    target.initial_enemy_strength = 79;
    donor.lead_enemy_unit_id = 0;
    donor.lead_enemy_tile = -1;
    donor.visible_enemies = {{neighbor, 29, 100, 8, false, true, 1, ArmyCategory::infantry, false, 1, 1, -2}};
    int island_calls = 0;
    const auto island = enumerate_and_simulate_opponent_reactions(
        game.position, capped_defs, 0, cap_routes, post, 0, game.position.countries.at(0), {}, island_calls);
    expect(island.empty() && island_calls > 0, "A hypothetical contact omitted by both lines cannot debit either");
    donor.visible_enemies.front().accounted_front = 0;
    const auto sampled = react(5);
    expect(sampled.actor.is_virtual && sampled.actor.accounted_front == 0 &&
               sampled.world.sectors[1].sim_subfronts[0].state.enemy_strength == 0 &&
               sampled.world.sectors[1].sim_subfronts[1].state.enemy_strength == 63 &&
               sampled.world.sectors[0].enemy_strength == 90,
           "Carry a hypothetical contact's original line even if its tile lies nearer another final anchor");
    auto single = before;
    single.world.sectors.resize(1);
    const auto counter = [&](const SimulatedReaction& response, int mode, int used) {
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = 0;
        trial.ai_ablation.operator_trial.reinforcement_mode = mode;
        ReachabilityCache routes(game.position, trial, visible, 4);
        JointSearchConfig cfg;
        cfg.max_node_budget = 96;
        bool truncated = false;
        simulate_best_friendly_counteraction(game.position, trial, 0, routes, response,
                                             game.position.countries.at(0), cfg, used, nullptr, &truncated);
        return std::pair{used, truncated};
    };
    expect(counter(single, 8, 95) == std::pair{95, false} && counter(single, 8, 96) == std::pair{96, false},
           "Without a second theater there is no push to evaluate or truncate");
    auto opportunity = before;
    auto& push = opportunity.world.sectors[1];
    push.own_strength = 200;
    expect(counter(opportunity, 8, 96) == std::pair{96, false}, "No target or actor, no push query");
    push.target_tile = 44;
    expect(counter(opportunity, 8, 96) == std::pair{96, false}, "No actor, no push query");
    push.lead_own_tile = 27;
    push.lead_own_unit_id = game.position.tiles[27].unit->identity;
    expect(counter(opportunity, 8, 95) == std::pair{96, false} && counter(opportunity, 8, 96) == std::pair{96, true},
           "A possible second front still pays for its reachability check");

    // The ordinary enhanced decision uses the same eligibility rule. No
    // explicit seat experiment is required. A real route miss stays charged.
    const auto charged = std::pair{96, false};
    const auto empty = std::pair{95, false};
    const auto cutoff = std::pair{96, true};
    expect(counter(single, 0, 95) == charged, "Preserve the comparison arm outside a decision");
    {
        CandidateDecision active(0, true);
        expect(counter(single, 0, 95) == (CandidateDecision::built ? empty : charged) &&
                   counter(single, 0, 96) == (CandidateDecision::built ? charged : cutoff),
               "Empty reactions cannot consume or truncate the enhanced decision");
        expect(counter(opportunity, 0, 95) == charged && counter(opportunity, 0, 96) == cutoff,
               "Pay for a second front even if the route is too long");
        push.player_owned = true;
        expect(counter(opportunity, 0, 95) == (CandidateDecision::built ? empty : charged),
               "A player front is unavailable for this response");
        CandidateDecision other(1, true);
        expect(counter(single, 0, 95) == charged, "The guard follows the deciding country");
    }
    expect(counter(single, 0, 96) == cutoff, "Counter charge scope must unwind");
}


void test_wave6_hardening_invariants(const CombatDefinitions& defs) {
    // 1. P1-1: Hidden enemy fortification on an invisible tile MUST NOT alter strategy scores or orders.
    {
        auto a = make_grid_state(24, 6, {26, 44});
        place_city(a, 0, 26, 0, 3, 0, 0);
        place_city(a, 1, 44, 0, 3, 1, 0);
        place_unit(a, 0, 27, 0, 120, 0);
        // Tile 42 is hostile land well outside sight of country 0 (distance 15 > sight 4).
        a.position.tiles[42].country = 1;
        a.position.countries.at(1).territory_order.push_back(42);
        auto b = a;
        b.position.tiles[42].installation = 1;
        b.position.tiles[42].installation_durability = 100;
        const auto vis_a = compute_theater_visibility(a.position, defs, 0);
        expect(vis_a[42] == 0, "tile 42 must be hidden in fog");
        PlatformRandom ra(1805), rb(1805);
        const AiSearchBounds bounds{0, 0, 24, 6};
        const AiStrategyContext sctx{0, 0, 0, true};
        const auto cand_a = query_ai_strategic_candidates(a.position, defs, 0, 27, bounds, sctx, ra, vis_a, nullptr);
        const auto cand_b = query_ai_strategic_candidates(b.position, defs, 0, 27, bounds, sctx, rb, vis_a, nullptr);
        expect(cand_a.size() == cand_b.size(), "hidden fort must not change candidate count");
        for (std::size_t i = 0; i < cand_a.size(); ++i) {
            expect(cand_a[i].score == cand_b[i].score && cand_a[i].first == cand_b[i].first,
                   "hidden enemy fortification leaked into query_ai_strategic_candidates score");
        }
    }

    // 2. P1-4: Under city_industry, tactical planning MUST NOT advance saved gameplay PlatformRandom.
    {
        auto g = make_grid_state(24, 6, {26, 44});
        place_city(g, 0, 26, 0, 3, 0, 0);
        place_city(g, 1, 44, 0, 3, 1, 0);
        place_unit(g, 0, 27, 0, 120, 0);
        place_unit(g, 1, 30, 0, 110, 0);
        const auto saved_platform = g.platform_random.state();
        const AiSearchBounds bounds{0, 0, 24, 6};
        (void)plan_ai_action(g.position, defs, g.battle, 0, bounds, g.platform_random, AiPolicy::enhanced);
        expect(g.platform_random.state() == saved_platform,
               "city_industry tactical planning must not mutate saved gameplay PlatformRandom");
    }

    // 2b. P1-NEW-1: Global `next_unit_identity` allocator increments in fog MUST NOT alter tactical planning.
    {
        auto a = make_grid_state(24, 6, {26, 44});
        place_city(a, 0, 26, 0, 3, 0, 0);
        place_city(a, 1, 44, 0, 3, 1, 0);
        place_unit(a, 0, 27, 0, 120, 0);
        place_unit(a, 1, 30, 0, 110, 0);
        a.position.next_unit_identity = 195;
        auto b = a;
        b.position.next_unit_identity = 196;
        const AiSearchBounds bounds{0, 0, 24, 6};
        PlatformRandom ra(1805), rb(1805);
        const auto pa = plan_ai_action(a.position, defs, a.battle, 0, bounds, ra, AiPolicy::enhanced);
        const auto pb = plan_ai_action(b.position, defs, b.battle, 0, bounds, rb, AiPolicy::enhanced);
        expect(pa == pb, "Global next_unit_identity allocator must never alter tactical AI plan");
    }

    // 2c. Advance the allocator BEFORE adding a friendly unit. This tests the indirect
    // dependency missed by changing only the next free ID on an already populated board.
    {
        auto a = make_grid_state(24, 6, {26, 44});
        place_city(a, 0, 26, 0, 3, 0, 0);
        place_city(a, 1, 44, 0, 3, 1, 0);
        place_unit(a, 1, 30, 0, 110, 0);
        auto b = a;
        b.position.next_unit_identity += 24;
        const auto first = place_unit(a, 0, 27, 0, 120, 0);
        const auto second = place_unit(b, 0, 27, 0, 120, 0);
        expect(first != second, "Recruit IDs must differ in this fixture");
        auto trial = defs;
        auto& op = trial.ai_ablation.operator_trial;
        expect(!op.omit_plan_unit_ids, "Local plan seed experiment must default off");
        op.seat = 1;
        op.omit_plan_unit_ids = true;
        expect(!op.plan_without_unit_ids(0), "Local plan seed experiment must respect seat isolation");
        op.seat = 0;
        static thread_local std::int64_t seed = -1;
        struct RestoreCounter {
            OperatorEventSink saved = operator_counter;
            ~RestoreCounter() { operator_counter = saved; }
        } restore;
        operator_counter = [](int seat, std::string_view name, std::int64_t value) {
            if (seat == 0 && name == "local_plan_seed") seed = value;
        };
        const auto sample = [&](const auto& g) {
            seed = -1;
            PlatformRandom rng(1805);
            const auto prior = rng.state();
            const auto plan = plan_ai_action(g.position, trial, g.battle, 0, {0, 0, 24, 6}, rng, AiPolicy::enhanced);
            expect(seed > 0 && rng.state() == prior, "Observe a local seed without consuming settlement RNG");
            return std::pair{seed, plan};
        };
        const auto reference = sample(a);
        expect(reference == sample(b), "Hidden spawns cannot change the planning seed via new friendly serials");
        b.position.tiles[27].unit->strength -= 1;
        expect(sample(b).first != reference.first, "Visible strength still contributes to the local planning seed");
    }

    // Serial order cannot bias a bounded contact shortlist or determinization.
    {
        auto a = make_grid_state(80, 6, {26, 74}, true);
        place_city(a, 0, 26, 0, 3, 0, 0);
        place_city(a, 1, 74, 0, 3, 1, 0);
        place_unit(a, 0, 27, 0, 120, 0);
        a.battle.round = 5;
        auto b = a;
        b.position.next_unit_identity += 70;
        const auto x = place_unit(a, 1, 28, 0, 110, 0);
        const auto y = place_unit(b, 1, 28, 0, 110, 0);
        for (int i = 0; i < 49; ++i) {
            const TheaterContact c{1, 320 + i, 70, 4, 0, 4, false, 240 + i, 68, 3};
            a.position.countries.at(0).observed_contacts.emplace(100 + i, c);
            b.position.countries.at(0).observed_contacts.emplace(400 - i, c);
        }
        a.position.next_unit_identity = b.position.next_unit_identity = 500;
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = 0;
        trial.ai_ablation.operator_trial.omit_plan_unit_ids = true;
        const auto vis = compute_theater_visibility(a.position, trial, 0);
        const auto sample = [&](const auto& g) {
            return build_theater_belief_state(g.position, trial, g.battle, 0, vis);
        };
        const auto u = sample(a), v = sample(b);
        expect(x != y && u.updated_contacts.contains(x) && v.updated_contacts.contains(y) &&
                   !v.updated_contacts.contains(x), "Keep the actual visible contact identity");
        expect(u.vanished_contacts.size() == 48 && v.vanished_contacts.size() == 48,
               "Both hidden rosters must hit the retention cap");
        expect(u.info_set_hash == v.info_set_hash && u.tile_beliefs == v.tile_beliefs &&
                   u.sector_beliefs == v.sector_beliefs, "Allocator order changed the bounded belief");
        for (std::size_t i = 0; i < u.vanished_contacts.size(); ++i)
            expect(u.vanished_contacts[i].last_tile == v.vanished_contacts[i].last_tile,
                   "Equal priority contact order must be observational");
        b.position.tiles[28].unit->strength -= 1;
        expect(sample(b).info_set_hash != u.info_set_hash, "Changed visible opposition must be observable");
        auto tracks = u.updated_contacts;
        tracks.at(x).prev_seen_round += 1;
        expect(compute_info_set_hash(a.position, 0, a.battle.round, vis, tracks, true) != u.info_set_hash,
               "Track history survives removal of serials from the seed");
    }

    // 3. P2-6: INT32_MAX prev_strength (2,147,483,647) with same-round resight must not overflow signed 32-bit
    // arithmetic in either the 4x/3x comparison or growth_delta/growth_denom summation.
    {
        auto g = make_grid_state(24, 6, {26, 44});
        place_city(g, 0, 26, 0, 3, 0, 0);
        place_city(g, 1, 44, 0, 3, 1, 0);
        place_unit(g, 0, 27, 0, 120, 0);
        place_unit(g, 1, 29, 0, 75, 0);
        const auto fid = g.position.tiles[29].unit->identity;
        g.battle.round = 5;
        // Same seen_round == battle.round and same last_tile == 29 so lines 443-445 preserve prev_strength = INT32_MAX!
        g.position.countries.at(0).observed_contacts[fid] =
            TheaterContact{1, 29, 75, 5, 0, 8, false, 29, std::numeric_limits<int>::max(), 4};
        const auto vis = compute_theater_visibility(g.position, defs, 0);
        const auto b = build_theater_belief_state(g.position, defs, g.battle, 0, vis);
        const int p_ret = b.sector_beliefs[0].posture.prob_permille[static_cast<int>(EnemyPosture::withdrawal)];
        expect(p_ret >= 0 && p_ret <= 1000 && b.sector_beliefs[0].posture.prob_permille[0] >= 0,
               "64-bit/double widened INT32_MAX prev_strength arithmetic must remain bounded and well-defined");
    }

    // 4. P1-3: Large-map (>4096 tiles) PerTurnVisibilityBeliefCache MUST invalidate on prev_tile,
    // full-width seen_round (299 vs 43 mod 256), and public objective mutations.
    {
        constexpr int W = 96;
        constexpr int H = 48; // 4608 tiles > 4096 large-map threshold!
        auto base = make_grid_state(W, H, {10 + 10 * W, 30 + 10 * W});
        base.battle.round = 300;
        place_city(base, 0, 10 + 10 * W, 0, 3, 0, 0);
        place_city(base, 1, 30 + 10 * W, 0, 3, 1, 0);
        place_unit(base, 0, 12 + 10 * W, 1, 160, 0); // Cavalry scout
        // Place visible enemy at (14,10): distance 4 from city (10,10), inside sight!
        const int foe_tile = 14 + 10 * W;
        const auto fid = place_unit(base, 1, foe_tile, 0, 150, 0);
        base.position.countries.at(0).observed_contacts[fid] =
            TheaterContact{1, foe_tile, 150, 300, 0, 6, false, 18 + 10 * W, 150, 299}; // advancing toward own city
        // Vanished contact at unseen enemy tile with seen_round=299 (alive at R300) vs 43 (expired, 299 % 256 == 43!).
        const int hidden_tile = 29 + 10 * W;
        base.position.countries.at(0).observed_contacts[9001] =
            TheaterContact{1, hidden_tile, 200, 299, 0, 6, false, -1, 0, 0};

        auto mutated = base;
        mutated.position.countries.at(0).observed_contacts[fid].prev_tile = 11 + 10 * W; // retreating away!
        mutated.position.countries.at(0).observed_contacts[9001].seen_round = 43;        // expired mod-256 twin!
        mutated.position.tiles[30 + 10 * W].objective = 1;                               // public objective flip!

        // Warm thread_local cache in plan_ai_action on `base`, then immediately plan on `mutated`.
        const AiSearchBounds bounds{0, 0, W, H};
        PlatformRandom r1(1805), r2(1805), r3(1805);
        (void)plan_ai_action(base.position, defs, base.battle, 0, bounds, r1, AiPolicy::enhanced);
        const auto warm_plan = plan_ai_action(mutated.position, defs, mutated.battle, 0, bounds, r2, AiPolicy::enhanced);
        // Cold call after flushing with different round ensures fresh cache build on `mutated`.
        auto flush_state = base;
        flush_state.battle.round = 99;
        (void)plan_ai_action(flush_state.position, defs, flush_state.battle, 0, bounds, r3, AiPolicy::enhanced);
        PlatformRandom r4(1805);
        const auto cold_plan = plan_ai_action(mutated.position, defs, mutated.battle, 0, bounds, r4, AiPolicy::enhanced);
        expect(warm_plan == cold_plan,
               "Large-map warm cache plan must match cold plan identically after prev_tile/seen_round/objective mutation");
        auto mode = defs;
        mode.ai_ablation.operator_trial.seat = 0;
        for (bool isolated : {false, true, false}) {
            mode.ai_ablation.operator_trial.omit_plan_unit_ids = isolated;
            PlatformRandom rng(1805);
            const auto prior = rng.state();
            (void)plan_ai_action(mutated.position, mode, mutated.battle, 0, bounds, rng, AiPolicy::enhanced);
            const auto* live = last_ai_plan_cached_belief();
            mode.ai_ablation.operator_trial.omit_plan_unit_ids = isolated || CandidateDecision::built;
            const auto sight = compute_theater_visibility(mutated.position, mode, 0);
            const auto fresh = build_theater_belief_state(mutated.position, mode, mutated.battle, 0, sight);
            expect(live && live->info_set_hash == fresh.info_set_hash && rng.state() == prior,
                   "Warm belief mode disagrees with fresh computation or consumed platform random");
        }
        // Same nominal G/U and ID settings, different retention semantics.
        // A stale immobile contact cannot survive an inspection. An old
        // control cache can still let it influence the sector posterior.
        auto overlap = base;
        overlap.position.countries.at(0).observed_contacts[9002] =
            TheaterContact{1, 11 + 10 * W, 300, 299, static_cast<std::int8_t>(ArmyCategory::fort), 0};
        mode.ai_ablation.operator_trial.omit_plan_unit_ids = true;
        mode.ai_ablation.operator_trial.mask = 3;
        const auto covered = compute_theater_visibility(overlap.position, mode, 0);
        expect(covered[11 + 10 * W], "expected swept location");
        std::vector<SectorBelief> reference;
        for (auto policy : {AiPolicy::local, AiPolicy::enhanced, AiPolicy::local}) {
            PlatformRandom rng(1805);
            (void)plan_ai_action(overlap.position, mode, overlap.battle, 0, bounds, rng, policy);
            const auto* live = last_ai_plan_cached_belief();
            const CandidateDecision scope(0, policy == AiPolicy::enhanced);
            const auto fresh = build_theater_belief_state(overlap.position, mode, overlap.battle, 0, covered);
            expect(live && live->sector_beliefs == fresh.sector_beliefs &&
                   live->updated_contacts == fresh.updated_contacts && !fresh.updated_contacts.contains(9002),
                   "mixed contact retention in a warm cache");
            if (policy == AiPolicy::local) reference = fresh.sector_beliefs;
            if (CandidateDecision::active(0)) expect(reference != fresh.sector_beliefs, "insensitive retention control");
        }
        // Verify belief state distinguishes both advancing vs retreating prev_tile and R299 vs R43 contact expiry.
        const auto vis = compute_theater_visibility(base.position, defs, 0);
        const auto b_adv = build_theater_belief_state(base.position, defs, base.battle, 0, vis);
        const auto b_ret = build_theater_belief_state(mutated.position, defs, mutated.battle, 0, vis);
        expect(b_adv.updated_contacts.contains(9001) && !b_ret.updated_contacts.contains(9001),
               "Contact at seen_round=299 must stay live at R300 while mod-256 twin seen_round=43 must expire");
        expect(b_ret.sector_beliefs[0].posture.prob_permille[static_cast<int>(EnemyPosture::withdrawal)] >
                   b_adv.sector_beliefs[0].posture.prob_permille[static_cast<int>(EnemyPosture::withdrawal)],
               "prev_tile retreat vs advance must shift DBN withdrawal posterior");

        // 5. Wave 8: Public owner/terrain non-overlapping cache key + INT32_MAX objective + 100M vanished-contact overflow guard.
        auto big_mem = base;
        big_mem.position.countries.at(0).observed_contacts[9001].strength = 100000000;
        const auto b_big = build_theater_belief_state(big_mem.position, defs, big_mem.battle, 0, vis);
        bool saw_positive_big = false;
        for (const auto& [tid, tb] : b_big.tile_beliefs) {
            (void)tid;
            expect(tb.expected_strength >= 0 && tb.max_contact_strength >= 0,
                   "100M vanished-contact expected_strength/max_contact_strength must never overflow negative");
            if (tb.expected_strength > 1000000) saw_positive_big = true;
        }
        expect(saw_positive_big, "100M vanished contact must contribute large positive expected strength");

        auto obj_max = base;
        obj_max.position.tiles[30 + 10 * W].objective = std::numeric_limits<int>::max();
        PlatformRandom r5(1805);
        (void)plan_ai_action(obj_max.position, defs, obj_max.battle, 0, bounds, r5, AiPolicy::enhanced);
    }

    // 6. Wave 8: Truce cleanup on unseen open-sea fleet MUST NOT leak whether unseen fleet stayed or moved.
    {
        auto stay = make_grid_state(24, 6, {26, 44});
        stay.battle.round = 6;
        initialize_theater_diplomacy(stay.position, defs, stay.battle, stay.strategy_random);
        place_city(stay, 0, 26, 0, 3, 0, 0);
        place_city(stay, 1, 44, 0, 3, 1, 0);
        place_unit(stay, 0, 27, 0, 140, 0);
        // Make tiles 68 & 69 deep unseen open sea (far from friendly sight at col 2..3).
        stay.position.tiles[68].terrain_id = 1;
        stay.position.tiles[69].terrain_id = 1;
        const auto ship_id = place_unit(stay, 1, 68, 0, 180, 1);
        stay.position.tiles[68].unit->transported = true;
        stay.position.countries.at(0).observed_contacts[ship_id] = TheaterContact{1, 68, 180, 5, 3, 6, false};
        stay.position.countries.at(0).front.mission = FrontMission::advance;
        stay.position.countries.at(0).front.target = 68;
        stay.position.countries.at(0).front.sector = 1;
        stay.position.countries.at(0).theater_directives[1] =
            TheaterDirective{1, FrontMission::advance, 68, 70, {}, 5, 6, {}};

        auto moved = stay;
        moved.position.tiles[69].unit = moved.position.tiles[68].unit;
        moved.position.tiles[68].unit.reset();
        moved.position.tiles[68].country.reset();
        moved.position.tiles[69].country = 1;

        const auto vis_s = compute_theater_visibility(stay.position, defs, 0);
        const auto vis_m = compute_theater_visibility(moved.position, defs, 0);
        expect(vis_s[68] == 0 && vis_s[69] == 0 && vis_s == vis_m, "Unseen sea tiles 68/69 must remain strictly in fog");

        expect(apply_diplomatic_change(stay.position, defs, &stay.ai, 0, 1, DiplomaticStatus::truce, 6, "truce", 9),
               "Truce must apply on stay fixture");
        expect(apply_diplomatic_change(moved.position, defs, &moved.ai, 0, 1, DiplomaticStatus::truce, 6, "truce", 9),
               "Truce must apply on moved fixture");
        expect(!stay.position.countries.at(0).theater_directives.contains(1) &&
                   !moved.position.countries.at(0).theater_directives.contains(1) &&
                   stay.position.countries.at(0).front.target == -1 &&
                   moved.position.countries.at(0).front.target == -1,
               "Truce war-plan cleanup must be 100% fog-invariant to unseen open-sea fleet movement");

        // Wave 10 (P2-1): Pending submitted/followup commands MUST also be fog-invariant on truce cleanup!
        auto pend_stay = make_grid_state(24, 6, {26, 44});
        pend_stay.battle.round = 6;
        initialize_theater_diplomacy(pend_stay.position, defs, pend_stay.battle, pend_stay.strategy_random);
        place_city(pend_stay, 0, 26, 0, 3, 0, 0);
        place_city(pend_stay, 1, 44, 0, 3, 1, 0);
        place_unit(pend_stay, 0, 27, 0, 140, 0);
        pend_stay.position.tiles[68].terrain_id = 1;
        pend_stay.position.tiles[69].terrain_id = 1;
        place_unit(pend_stay, 1, 68, 0, 180, 1);
        pend_stay.position.tiles[68].unit->transported = true;
        pend_stay.ai.submitted = AiCommand{AiCommandKind::move, 0, -1, 27, 68, 0, false};
        pend_stay.ai.followup = AiFollowup{AiCommandKind::attack, -1, 27, 68, 0};
        auto pend_moved = pend_stay;
        pend_moved.position.tiles[69].unit = pend_moved.position.tiles[68].unit;
        pend_moved.position.tiles[68].unit.reset();
        pend_moved.position.tiles[68].country.reset();
        pend_moved.position.tiles[69].country = 1;
        expect(apply_diplomatic_change(pend_stay.position, defs, &pend_stay.ai, 0, 1, DiplomaticStatus::truce, 6, "truce", 9),
               "Pending truce must apply on stay");
        expect(apply_diplomatic_change(pend_moved.position, defs, &pend_moved.ai, 0, 1, DiplomaticStatus::truce, 6, "truce", 9),
               "Pending truce must apply on moved");
        expect(pend_stay.ai.submitted.has_value() == pend_moved.ai.submitted.has_value() &&
                   pend_stay.ai.followup.has_value() == pend_moved.ai.followup.has_value(),
               "Pending truce cleanup must not leak unseen open-sea fleet occupation");
    }

    // 7. Wave 10 (P2-3): 100M & stacked-contact sector/tile belief arithmetic MUST NEVER wrap negative or < mean!
    {
        auto big = make_grid_state(24, 6, {26, 44});
        big.battle.round = 6;
        place_city(big, 0, 26, 0, 3, 0, 0);
        place_city(big, 1, 44, 0, 3, 1, 0);
        place_unit(big, 0, 27, 0, 140, 0);
        for (std::uint64_t k = 1; k <= 3; ++k) {
            big.position.countries.at(0).observed_contacts[1000 + k] =
                TheaterContact{1, 44, 1'000'000'000, 5, 0, 8, false};
        }
        const auto vis_b = compute_theater_visibility(big.position, defs, 0);
        const auto b_dbn = build_theater_belief_state(big.position, defs, big.battle, 0, vis_b);
        for (const auto& [tid, tb] : b_dbn.tile_beliefs) {
            (void)tid;
            expect(tb.expected_strength >= 0, "DBN tile expected_strength must never wrap negative");
        }
        for (const auto& sb : b_dbn.sector_beliefs) {
            expect(sb.expected_hidden_strength >= 0 && sb.stddev_hidden_strength >= 0 &&
                       sb.upper_90_hidden_strength >= sb.expected_hidden_strength,
                   "DBN sector belief mean/stddev/upper90 must stay non-negative and upper90 >= mean");
        }
        CombatDefinitions no_dbn = defs;
        no_dbn.ai_ablation.disable_dbn_belief = true;
        const auto b_off = build_theater_belief_state(big.position, no_dbn, big.battle, 0, vis_b);
        expect(b_off.tile_beliefs.at(44).expected_strength > 0 &&
                   b_off.sector_beliefs[static_cast<std::size_t>(big.position.geographic_sectors.at(44))].expected_hidden_strength > 0,
               "DBN-disabled stacked contacts must saturate safely without signed wrap");

        // Wave 11 & Wave 12 (P2-NEW-1, P2-NEW-2, P2-1, P2-2, P3-1):
        // Place BOTH visible max-strength enemies (tiles 28, 29) AND stacked hidden max-strength contacts
        // (tile 33) inside the SAME sector 0 so hidden mass, visible mass, SCSA arms/urgency, and national
        // confidence/urgency all saturate cleanly in the exact asserted sector!
        constexpr int kVisTileA = 28;
        constexpr int kVisTileB = 29;
        constexpr int kHiddenSec0Tile = 33;
        expect(site_sector(big.position, kVisTileA) == 0 && site_sector(big.position, kVisTileB) == 0 &&
                   site_sector(big.position, kHiddenSec0Tile) == 0,
               "Saturation regression fixture must place visible and hidden threats in the same sector 0");
        expect(vis_b[kVisTileA] > 0 && vis_b[kVisTileB] > 0 && !vis_b[kHiddenSec0Tile],
               "Tiles 28/29 must be visible and tile 33 must be hidden in sector 0");
        big.position.countries.at(0).observed_contacts.clear();
        for (std::uint64_t k = 1; k <= 3; ++k) {
            big.position.countries.at(0).observed_contacts[2000 + k] =
                TheaterContact{1, kHiddenSec0Tile, std::numeric_limits<int>::max(), 5, 0, 8, false};
        }
        const auto fallback_view = query_epistemic_tile(big.position, defs, 0, vis_b, nullptr, kHiddenSec0Tile, 6);
        expect(fallback_view.has_hostile_unit && fallback_view.strength == std::numeric_limits<int>::max() &&
                   fallback_view.effective_strength > 0,
               "Fallback query_epistemic_tile must saturate stacked max-strength contacts without wrapping");
        const int public_accessor_str =
            query_epistemic_enemy_unit_strength(big.position, 0, vis_b, kHiddenSec0Tile, 6);
        expect(public_accessor_str == std::numeric_limits<int>::max(),
               "Public query_epistemic_enemy_unit_strength must saturate stacked max contacts instead of wrapping");

        place_unit(big, 1, kVisTileA, 0, std::numeric_limits<int>::max(), 0);
        place_unit(big, 1, kVisTileB, 0, std::numeric_limits<int>::max(), 0);
        for (bool disable_dbn : {false, true}) {
            CombatDefinitions run_defs = defs;
            run_defs.ai_ablation.disable_dbn_belief = disable_dbn;
            const auto tr_sat = evaluate_theater_joint_tree(big.position, run_defs, big.battle, 0);
            const auto sec0_it = std::find_if(tr_sat.summaries.begin(), tr_sat.summaries.end(),
                                              [](const TheaterSummary& s) { return s.sector == 0; });
            expect(sec0_it != tr_sat.summaries.end(), "Active sector 0 summary must exist");
            const auto& sec0 = *sec0_it;
            expect(sec0.estimated_enemy_threat == std::numeric_limits<int>::max(),
                   "Asserted sector 0 must carry saturated hidden threat mass");
            expect(sec0.enemy_threat == std::numeric_limits<int>::max(),
                   "Same-sector visible + saturated hidden enemy_threat must saturate at INT_MAX");
            expect(sec0.intel_confidence == 80,
                   "National confidence must widen visible sum before denominator (expected 80 for 2*INT_MAX visible + INT_MAX hidden)");
            expect(sec0.urgency >= 150,
                   "National urgency under two max-strength visible threats + max hidden must not wrap or drop");
            expect(sec0.subfront_count >= 1, "Sector 0 must expose at least one SCSA subfront");
            const auto& sf0 = sec0.subfronts[0];
            expect(sf0.enemy_strength == std::numeric_limits<int>::max(),
                   "SCSA subfront enemy_strength must saturate at INT_MAX");
            expect(sf0.urgency >= 150,
                   "SCSA subfront urgency must stay >= 150 without 32-bit wrap");
            expect(sf0.enemy_arms.inf_strength == std::numeric_limits<int>::max(),
                   "SCSA subfront infantry arms must saturate at INT_MAX");
            expect(sf0.enemy_arms.avg_health_permille >= 650 && sf0.enemy_arms.avg_health_permille <= 1000,
                   "SCSA subfront enemy_arms.avg_health_permille must not wrap to 100");
        }
    }

    // 8. Wave 10 (P2-2): Extreme codec-valid commander abilities (INT_MAX) MUST derive traits without overflow!
    {
        CommanderSnapshot extreme{};
        extreme.definition_id = 999;
        extreme.rank = std::numeric_limits<int>::max();
        extreme.nobility_rank = std::numeric_limits<int>::max();
        extreme.rank_experience = std::numeric_limits<int>::max();
        extreme.nobility_experience = std::numeric_limits<int>::max();
        extreme.abilities = {std::numeric_limits<int>::max(), std::numeric_limits<int>::max(),
                             std::numeric_limits<int>::max(), std::numeric_limits<int>::max(),
                             1, 1, 0};
        const auto traits = resolve_commander_traits(defs, extreme);
        expect(traits.risk_appetite >= -2 && traits.risk_appetite <= 2 &&
                   traits.concentration_bias >= -2 && traits.concentration_bias <= 2 &&
                   traits.reserve_threshold >= -2 && traits.reserve_threshold <= 2 &&
                   traits.retreat_threshold >= -2 && traits.retreat_threshold <= 2,
               "Extreme commander abilities must produce clamped traits without overflow");
        expect(commander_experience_stability(extreme) == 18, "Maximal commander experience must clamp to 18");
    }

    // 9. Wave 12 (P1, P2-3, P2-4): SO-ISMCTS determinization MUST NOT double-count remembered artillery/arms,
    //    MUST saturate stacked sampled enemy strength, and forward-model counterattack ratio MUST NOT overflow!
    {
        auto art_game = make_grid_state(24, 6, {26, 44});
        art_game.battle.round = 6;
        place_city(art_game, 0, 26, 0, 3, 0, 1);
        place_city(art_game, 1, 44, 0, 3, 1, 0);
        place_unit(art_game, 0, 27, 0, 140, 0);
        place_unit(art_game, 1, 28, 0, 90, 0); // Visible infantry in sector 0
        constexpr int kHiddenArtTile = 33;
        art_game.position.countries.at(0).observed_contacts[100] = TheaterContact{
            1, kHiddenArtTile, 80, 5, static_cast<std::int8_t>(ArmyCategory::artillery), 8, false};
        const auto vis_a = compute_theater_visibility(art_game.position, defs, 0);
        expect(vis_a[28] > 0 && !vis_a[kHiddenArtTile] && site_sector(art_game.position, kHiddenArtTile) == 0,
               "Visible infantry at 28 and hidden remembered artillery at 33 must both lie in sector 0");
        const auto belief_a = build_theater_belief_state(art_game.position, defs, art_game.battle, 0, vis_a);
        const auto tr_a = evaluate_theater_joint_tree(art_game.position, defs, art_game.battle, 0);
        const auto sec0_it = std::find_if(tr_a.summaries.begin(), tr_a.summaries.end(),
                                          [](const TheaterSummary& s) { return s.sector == 0; });
        expect(sec0_it != tr_a.summaries.end(), "Sector 0 summary must exist");
        expect(sec0_it->subfronts[0].observed_enemy_arms.art_strength == 0 &&
                   sec0_it->subfronts[0].observed_enemy_arms.inf_strength == 90 &&
                   sec0_it->subfronts[0].enemy_arms.art_strength > 0,
               "Subfront must separate visible observed_enemy_arms from belief-estimated enemy_arms");

        theater_search::SectorData sd{};
        sd.summary = *sec0_it;
        sd.observed_enemy_strength = 90;
        sd.land_enemy_strength = 90;
        sd.visible_enemies.push_back(theater_search::SectorActor{
            art_game.position.tiles[28].unit->identity, 28, 90, 8, false, false, 1, ArmyCategory::infantry, false});
        const std::vector<theater_search::SectorData> sd_vec{sd};
        const auto initial = theater_search::build_initial_world(art_game.position, defs, 0, sd_vec);
        const auto observed = theater_search::build_observed_world(initial, sd_vec);
        expect(observed.sectors[0].sim_subfronts[0].state.enemy_arms.art_strength == 0 &&
                   observed.sectors[0].sim_subfronts[0].state.enemy_arms.inf_strength == 90,
               "build_observed_world must reset enemy_arms to visible-only observed_enemy_arms before determinization");

        bool saw_absent = false;
        bool saw_present = false;
        for (int iter = 0; iter < 29; ++iter) {
            const auto det = theater_search::sample_belief_determinization(art_game.position, belief_a, observed, iter);
            const auto& sec = det.sectors[0];
            const auto& sf = sec.sim_subfronts[0].state;
            int actor_art = 0;
            int actor_total = 0;
            for (const auto& e : sec.visible_enemies) {
                actor_total += e.strength;
                if (e.category == ArmyCategory::artillery) actor_art += e.strength;
            }
            expect(sf.enemy_arms.art_strength == actor_art && sf.enemy_strength == actor_total,
                   "Determinized subfront artillery and total enemy strength must exactly match sampled actors (no double counting)");
            if (actor_art == 0) saw_absent = true;
            else saw_present = true;
        }
        expect(saw_absent && saw_present, "29 determinizations must cover both absent and present remembered artillery draws");

        // P2-3: Two max-strength remembered contacts must saturate sampled world enemy strength without wrapping negative.
        auto sat_sample = art_game;
        sat_sample.position.countries.at(0).observed_contacts.clear();
        sat_sample.position.countries.at(0).observed_contacts[301] =
            TheaterContact{1, 33, std::numeric_limits<int>::max(), 5, 0, 8, false};
        sat_sample.position.countries.at(0).observed_contacts[302] =
            TheaterContact{1, 34, std::numeric_limits<int>::max(), 5, 0, 8, false};
        const auto belief_sat = build_theater_belief_state(sat_sample.position, defs, sat_sample.battle, 0, vis_a);
        bool saw_saturated_draw = false;
        for (int iter = 0; iter < 29; ++iter) {
            const auto det = theater_search::sample_belief_determinization(sat_sample.position, belief_sat, observed, iter);
            const auto& sec = det.sectors[0];
            const auto& sf = sec.sim_subfronts[0].state;
            expect(sec.enemy_strength >= 0 && sec.land_enemy_strength >= 0 && sf.enemy_strength >= 0 &&
                       sf.enemy_arms.inf_strength >= 0,
                   "Sampled enemy strength and arms must never wrap negative under stacked max-strength contacts");
            if (sf.enemy_strength == std::numeric_limits<int>::max()) saw_saturated_draw = true;
        }
        expect(saw_saturated_draw, "Stacked max-strength contact draws must reach clean INT_MAX saturation");

        // P2-4: Forward-model 5x enemy > 2x own counterattack guard must use 64-bit arithmetic (460M * 5 overflows int32).
        auto ratio_world = observed;
        auto& rsec = ratio_world.sectors[0];
        rsec.own_strength = 24;
        rsec.enemy_strength = 460'000'090;
        rsec.land_enemy_strength = 460'000'090;
        rsec.lead_enemy_unit_id = art_game.position.tiles[28].unit->identity;
        rsec.lead_enemy_tile = 28;
        rsec.lead_enemy_strength = 460'000'090;
        rsec.lead_enemy_movement = 8;
        rsec.visible_enemies[0].strength = 460'000'090;
        rsec.sim_subfronts[0].state.own_strength = 24;
        rsec.sim_subfronts[0].state.enemy_strength = 460'000'090;
        rsec.home_thinned_amount = 0;
        theater_search::ReachabilityCache rc(art_game.position, defs, vis_a, 2);
        JointSearchConfig rcfg{};
        int rnodes = 0;
        const auto rxs = theater_search::enumerate_and_simulate_opponent_reactions(
            art_game.position, defs, 0, rc, ratio_world, 0, art_game.position.countries.at(0), rcfg, rnodes);
        const bool has_counterattack = std::any_of(rxs.begin(), rxs.end(), [](const auto& rx) {
            return rx.response.kind == "counterattack";
        });
        expect(has_counterattack,
               "Forward-model counterattack comparison (5 * 460M > 2 * 24) must not overflow 32-bit signed int");

        // Wave 13 (P3-2): Wounded visible infantry (90/180 -> 500 permille) + sampled remembered artillery (74/80)
        // must update sampled enemy_arms.avg_health_permille to exact weighted ratio (~630 permille) on present draws!
        auto wound_game = art_game;
        wound_game.position.tiles[28].unit->maximum_strength = 180;
        const auto tr_w = evaluate_theater_joint_tree(wound_game.position, defs, wound_game.battle, 0);
        const auto w0_it = std::find_if(tr_w.summaries.begin(), tr_w.summaries.end(),
                                        [](const TheaterSummary& s) { return s.sector == 0; });
        expect(w0_it != tr_w.summaries.end(), "Wounded sector 0 summary must exist");
        theater_search::SectorData wsd{};
        wsd.summary = *w0_it;
        wsd.observed_enemy_strength = 90;
        wsd.land_enemy_strength = 90;
        wsd.visible_enemies.push_back(theater_search::SectorActor{
            wound_game.position.tiles[28].unit->identity, 28, 90, 8, false, false, 1, ArmyCategory::infantry, false});
        const std::vector<theater_search::SectorData> wsd_vec{wsd};
        const auto w_obs = theater_search::build_observed_world(
            theater_search::build_initial_world(wound_game.position, defs, 0, wsd_vec), wsd_vec);
        const auto w_bel = build_theater_belief_state(wound_game.position, defs, wound_game.battle, 0, vis_a);
        bool saw_w_absent = false;
        bool saw_w_present = false;
        for (int iter = 0; iter < 29; ++iter) {
            const auto det = theater_search::sample_belief_determinization(wound_game.position, w_bel, w_obs, iter);
            const auto& sf = det.sectors[0].sim_subfronts[0].state;
            if (sf.enemy_arms.art_strength == 0) {
                expect(sf.enemy_arms.avg_health_permille == 500,
                       "Absent draw must preserve exact visible enemy avg_health_permille (500)");
                saw_w_absent = true;
            } else {
                const int expected_hp = static_cast<int>(((90LL + sf.enemy_arms.art_strength) * 1000LL) / (180LL + 80LL));
                expect(sf.enemy_arms.avg_health_permille == expected_hp && expected_hp > 500,
                       "Present draw must update sampled enemy_arms.avg_health_permille consistently with SCSA");
                saw_w_present = true;
            }
        }
        expect(saw_w_absent && saw_w_present, "Wounded health check must observe both absent and present draws");
    }

    // 10. Wave 13 (P1-1 & P1-2): Stationary remembered fort MUST NEVER march/counterattack, and
    //     sampled untransported infantry MUST NEVER cross an impassable sea strait into the opposite subfront!
    {
        // P1-1: Stationary fort (category=fort, movement=0)
        auto fort_game = make_grid_state(24, 6, {26, 44});
        fort_game.battle.round = 6;
        place_city(fort_game, 0, 26, 0, 3, 0, 1);
        place_city(fort_game, 1, 44, 0, 3, 1, 0);
        place_unit(fort_game, 0, 27, 0, 140, 0);
        constexpr int kHiddenFortTile = 32;
        fort_game.position.countries.at(0).observed_contacts[500] = TheaterContact{
            1, kHiddenFortTile, 150, 5, static_cast<std::int8_t>(ArmyCategory::fort), 0, false};
        const auto vis_f = compute_theater_visibility(fort_game.position, defs, 0);
        expect(!vis_f[kHiddenFortTile] && site_sector(fort_game.position, kHiddenFortTile) == 0,
               "Remembered fort at 32 must be hidden and inside sector 0");
        const auto bel_f = build_theater_belief_state(fort_game.position, defs, fort_game.battle, 0, vis_f);
        expect(!bel_f.vanished_contacts.empty() && bel_f.vanished_contacts[0].inferred_category == ArmyCategory::fort &&
                   bel_f.vanished_contacts[0].inferred_movement == 0,
               "Remembered fort must preserve inferred_movement == 0 in belief state");
        theater_search::ReachabilityCache rc_f(fort_game.position, defs, vis_f, 3);
        expect(rc_f.route_virtual(kHiddenFortTile, 26, 1, ArmyCategory::fort, 0, false).turns == 99 &&
                   rc_f.route_virtual(kHiddenFortTile, 26, 1, ArmyCategory::fort, 6, false).turns == 99,
               "ReachabilityCache::route_virtual must never route a stationary fort");
        const auto tr_f = evaluate_theater_joint_tree(fort_game.position, defs, fort_game.battle, 0);
        for (const auto& c : tr_f.candidates) {
            expect(c.anticipated_counter.actor_unit_id != 500,
                   "Stationary remembered fort 500 must never be bound as a mobile Ply-2 counterattacker");
        }
        theater_search::SectorData fsd{};
        fsd.summary = tr_f.summaries[0];
        const std::vector<theater_search::SectorData> fsd_vec{fsd};
        const auto f_obs = theater_search::build_observed_world(
            theater_search::build_initial_world(fort_game.position, defs, 0, fsd_vec), fsd_vec);
        for (int iter = 0; iter < 16; ++iter) {
            const auto det = theater_search::sample_belief_determinization(fort_game.position, bel_f, f_obs, iter);
            for (const auto& actor : det.sectors[0].visible_enemies) {
                expect(actor.category != ArmyCategory::fort && actor.movement > 0,
                       "Sampled mobile actor list must exclude stationary forts");
            }
        }

        // P1-2: Two landmasses separated by an impassable sea strait inside one sector!
        auto strait = make_grid_state(32, 12, {160});
        strait.battle.round = 6;
        for (int x = 0; x < 32; ++x) {
            auto& sea = strait.position.tiles[static_cast<std::size_t>(6 * 32 + x)];
            sea.terrain_id = 1;
            sea.country.reset();
        }
        // North landmass (rows 0..5): anchor city at (2, 3) = tile 98, own unit at 99;
        // hidden remembered infantry at (24, 1) = tile 56 (closer in hex distance to South anchor 280 than North anchor 98!).
        // South landmass (rows 7..11): anchor city at (24, 8) = tile 280, own unit at 279, hostile city at (27, 8) = tile 283.
        place_city(strait, 0, 98, 0, 3, 0, 0);
        place_unit(strait, 0, 99, 0, 120, 0);
        place_city(strait, 0, 280, 0, 3, 0, 1);
        place_unit(strait, 0, 279, 0, 150, 0);
        place_city(strait, 1, 283, 0, 3, 0, 0);
        constexpr int kNorthHiddenTile = 56;
        strait.position.countries.at(0).observed_contacts[600] = TheaterContact{
            1, kNorthHiddenTile, 250, 5, static_cast<std::int8_t>(ArmyCategory::infantry), 8, false};
        const auto vis_s = compute_theater_visibility(strait.position, defs, 0);
        expect(!vis_s[kNorthHiddenTile] &&
                   strait.position.grid.distance(kNorthHiddenTile, 280) <
                       strait.position.grid.distance(kNorthHiddenTile, 98),
               "Strait witness requires hidden north infantry to be closer in raw hex distance to south anchor 280");
        const auto land_comp = compute_dry_land_components(strait.position);
        const int comp_north = land_comp[98];
        const int comp_south = land_comp[280];
        expect(comp_north >= 0 && comp_south >= 0 && comp_north != comp_south &&
                   land_comp[kNorthHiddenTile] == comp_north,
               "North and south anchors must lie on distinct dry-land components with tile 56 on north component");
        const auto tr_s = evaluate_theater_joint_tree(strait.position, defs, strait.battle, 0);
        expect(tr_s.summaries.size() == 1 && tr_s.summaries[0].subfront_count == 2,
               "Strait sector must split into 2 SCSA subfronts across the water barrier");
        const auto& sum_s = tr_s.summaries[0];
        const int north_sf = (sum_s.subfronts[0].land_component == comp_north) ? 0 : 1;
        const int south_sf = 1 - north_sf;
        expect(sum_s.subfronts[static_cast<std::size_t>(north_sf)].land_component == comp_north &&
                   sum_s.subfronts[static_cast<std::size_t>(south_sf)].land_component == comp_south,
               "The two SCSA subfronts must carry the distinct north and south land_component IDs");

        const auto bel_s = build_theater_belief_state(strait.position, defs, strait.battle, 0, vis_s);
        theater_search::SectorData ssd{};
        ssd.summary = sum_s;
        const std::vector<theater_search::SectorData> ssd_vec{ssd};
        const auto s_init = theater_search::build_initial_world(strait.position, defs, 0, ssd_vec);
        const auto s_obs = theater_search::build_observed_world(s_init, ssd_vec);
        int present_draws = 0;
        for (int iter = 0; iter < 29; ++iter) {
            const auto det = theater_search::sample_belief_determinization(strait.position, bel_s, s_obs, iter);
            const auto& sec = det.sectors[0];
            const auto& nsf = sec.sim_subfronts[static_cast<std::size_t>(north_sf)].state;
            const auto& ssf = sec.sim_subfronts[static_cast<std::size_t>(south_sf)].state;
            bool ghost_present = false;
            for (const auto& a : sec.visible_enemies) {
                if (a.id == 600) {
                    expect(land_comp[static_cast<std::size_t>(a.tile)] == comp_north,
                           "Untransported north infantry posterior must stay on north landmass");
                    expect(a.accounted_front == north_sf, "Preserve the same line for sampled reinforcement");
                    ghost_present = true;
                }
            }
            if (ghost_present) {
                ++present_draws;
                expect(nsf.enemy_strength >= 200,
                       "Sampled north infantry must contribute its strength to the north landmass subfront");
                expect(ssf.enemy_strength == ssf.observed_enemy_strength || ssf.enemy_strength < 200,
                       "Sampled north infantry must NEVER teleport across the impassable strait into the south subfront");
            }
        }
        expect(present_draws > 0, "Strait witness must sample present north infantry draws");
    }

    // 11. Wave 14 hardening:
    //     (a) P1-A (3-landmass & 1-subfront disconnected island): untransported dry-land enemy on a 3rd disconnected
    //         landmass (neither sf0 nor sf1) must NEVER credit an unreachable subfront across water in SCSA or ISMCTS.
    //     (b) P1-B (ReachabilityCache range legality): range-1 melee units must NEVER bind an occupied hostile target
    //         at distance 2 (nor cross-water friendly standoff), while range 1..2 artillery validly engages at distance 2
    //         and range 2..2 heavy artillery obeys min_range == 2.
    {
        // (a1) Three-landmass sector (NW Island A, NE Island C, South Island B):
        auto tri = make_grid_state(32, 12, {160});
        tri.battle.round = 6;
        for (int x = 0; x < 32; ++x) {
            auto& sea = tri.position.tiles[static_cast<std::size_t>(6 * 32 + x)];
            sea.terrain_id = 1;
            sea.country.reset();
        }
        for (int y = 0; y < 6; ++y) {
            auto& sea = tri.position.tiles[static_cast<std::size_t>(y * 32 + 15)];
            sea.terrain_id = 1;
            sea.country.reset();
        }
        place_city(tri, 0, 98, 0, 3, 0, 0);  // (2, 3) Island A
        place_unit(tri, 0, 99, 0, 120, 0);
        place_city(tri, 0, 280, 0, 3, 0, 1); // (24, 8) Island B
        place_unit(tri, 0, 279, 0, 150, 0);
        place_city(tri, 1, 283, 0, 3, 0, 0); // (27, 8) Island B hostile objective
        constexpr int kThirdIslandTile = 56; // (24, 1) Island C
        tri.position.countries.at(0).observed_contacts[700] = TheaterContact{
            1, kThirdIslandTile, 250, 5, static_cast<std::int8_t>(ArmyCategory::infantry), 8, false};
        const auto vis_tri = compute_theater_visibility(tri.position, defs, 0);
        const auto lc_tri = compute_dry_land_components(tri.position);
        expect(!vis_tri[kThirdIslandTile] && lc_tri[98] >= 0 && lc_tri[280] >= 0 && lc_tri[kThirdIslandTile] >= 0 &&
                   lc_tri[98] != lc_tri[280] && lc_tri[kThirdIslandTile] != lc_tri[98] &&
                   lc_tri[kThirdIslandTile] != lc_tri[280],
               "Three-landmass fixture must have 3 distinct dry-land components with tile 56 hidden on island C");
        const auto tr_tri = evaluate_theater_joint_tree(tri.position, defs, tri.battle, 0);
        expect(tr_tri.summaries.size() == 1 && tr_tri.summaries[0].subfront_count == 2,
               "Three-landmass sector must split into 2 SCSA subfronts on islands A and B");
        expect(tr_tri.summaries[0].subfronts[0].enemy_strength == 0 &&
                   tr_tri.summaries[0].subfronts[1].enemy_strength == 0,
               "SCSA must never credit 3rd-island untransported infantry into island A or island B subfronts");
        const auto bel_tri = build_theater_belief_state(tri.position, defs, tri.battle, 0, vis_tri);
        theater_search::SectorData tsd{};
        tsd.summary = tr_tri.summaries[0];
        const std::vector<theater_search::SectorData> tsd_vec{tsd};
        const auto t_init = theater_search::build_initial_world(tri.position, defs, 0, tsd_vec);
        const auto t_obs = theater_search::build_observed_world(t_init, tsd_vec);
        int present_tri = 0;
        for (int iter = 0; iter < 29; ++iter) {
            const auto det = theater_search::sample_belief_determinization(tri.position, bel_tri, t_obs, iter);
            const auto& sec = det.sectors[0];
            for (const auto& a : sec.visible_enemies) {
                if (a.id == 700) {
                    expect(a.is_virtual && a.accounted_front == -2,
                           "Third-island presence must remain visible to the model without lending any balance");
                    ++present_tri;
                }
            }
            expect(sec.sim_subfronts[0].state.enemy_strength == 0 && sec.sim_subfronts[1].state.enemy_strength == 0,
                   "3rd-island untransported infantry must contribute 0 strength to both unreachable subfronts");
        }
        expect(present_tri > 0, "Three-landmass witness must sample present 3rd-island contact draws");

        // (a2) Single-subfront disconnected island: visible/hidden untransported enemy on island C must not credit island A.
        auto solo_isl = make_grid_state(32, 12, {160});
        solo_isl.battle.round = 6;
        for (int y = 0; y < 12; ++y) {
            auto& sea = solo_isl.position.tiles[static_cast<std::size_t>(y * 32 + 15)];
            sea.terrain_id = 1;
            sea.country.reset();
        }
        place_city(solo_isl, 0, 98, 0, 3, 0, 0);
        place_unit(solo_isl, 0, 99, 0, 140, 0);
        solo_isl.position.countries.at(0).observed_contacts[701] = TheaterContact{
            1, 56, 220, 5, static_cast<std::int8_t>(ArmyCategory::infantry), 8, false};
        const auto tr_solo = evaluate_theater_joint_tree(solo_isl.position, defs, solo_isl.battle, 0);
        expect(tr_solo.summaries.size() == 1 && tr_solo.summaries[0].subfront_count == 1 &&
                   tr_solo.summaries[0].subfronts[0].enemy_strength == 0,
               "Single-subfront SCSA must not credit an untransported enemy on a disconnected island");

        // (b) ReachabilityCache exact attack-range & cross-water standoff guards:
        auto sea_gap = make_grid_state(16, 10, {40});
        sea_gap.battle.round = 6;
        for (int x = 0; x < 16; ++x) {
            auto& sea = sea_gap.position.tiles[static_cast<std::size_t>(5 * 16 + x)];
            sea.terrain_id = 1;
            sea.country.reset();
        }
        const int target_city = 4 * 16 + 8;  // (8, 4) north coast
        const int south_coast = 6 * 16 + 8;  // (8, 6) south coast, distance 2 across 1 sea hex
        const int south_back = 7 * 16 + 8;   // (8, 7) 1 hex inland on south island
        place_city(sea_gap, 0, target_city, 0, 3, 0, 1);
        place_unit(sea_gap, 0, target_city, 0, 140, 0); // visibly occupied target
        place_unit(sea_gap, 1, south_back, 0, 150, 0);  // range 1..1 infantry
        const auto vis_gap = compute_theater_visibility(sea_gap.position, defs, 0);
        expect(vis_gap[target_city] > 0 && vis_gap[south_back] > 0 &&
                   sea_gap.position.grid.distance(south_coast, target_city) == 2,
               "Sea-gap fixture must place hostile infantry visible on south island at min distance 2");
        theater_search::ReachabilityCache rc_inf(sea_gap.position, defs, vis_gap, 3);
        expect(rc_inf.route(south_back, target_city).turns == 99 &&
                   rc_inf.route_attack(south_back, target_city).turns == 99,
               "Range-1 infantry must NEVER route to an occupied hostile target at distance 2 across water");
        expect(rc_inf.route_virtual(south_back, target_city, 1, ArmyCategory::infantry, 8, false, true).turns == 99 &&
                   rc_inf.route_virtual(south_back, target_city, 1, ArmyCategory::infantry, 8, false, false).turns == 99,
               "Virtual range-1 infantry must NEVER route to an occupied hostile target at distance 2 across water");
        expect(rc_inf.route_virtual(south_back, target_city, 1, ArmyCategory::cavalry, 12, false, true).turns == 99,
               "Virtual range-1 cavalry must NEVER route to an occupied hostile target at distance 2 across water");

        // Positive control: range 1..2 artillery CAN legally bombard across the 1-hex sea strip from distance 2!
        auto sea_art = sea_gap;
        sea_art.position.tiles[south_back].unit->definition_index = 2; // artillery 1..2
        theater_search::ReachabilityCache rc_art(sea_art.position, defs, vis_gap, 3);
        expect(rc_art.route(south_back, target_city).turns == 1 &&
                   rc_art.route_attack(south_back, target_city).turns == 1,
               "Range-1..2 artillery must validly reach distance-2 firing position across 1 sea hex");
        expect(rc_art.route_virtual(south_back, target_city, 1, ArmyCategory::artillery, 6, false, true).turns == 1,
               "Virtual range-1..2 artillery must validly reach distance-2 firing position across 1 sea hex");

        // Heavy range 2..2 artillery min_range guard: adjacent-only tile (distance 1) is NOT a legal shot!
        auto heavy_defs = defs;
        heavy_defs.armies.push_back({12, ArmyCategory::artillery, 0, 26, 34, 3, 2, 2, 150, 6, 4});
        auto heavy_box = make_grid_state(8, 6, {10});
        for (int i = 0; i < heavy_box.position.grid.tile_count(); ++i) {
            heavy_box.position.tiles[static_cast<std::size_t>(i)].terrain_id = 1;
            heavy_box.position.tiles[static_cast<std::size_t>(i)].country.reset();
        }
        const int h_tgt = 2 * 8 + 3;
        const int h_adj = 2 * 8 + 4; // distance 1, isolated 1-tile island so cannot back up to distance 2
        heavy_box.position.tiles[h_tgt].terrain_id = 0;
        heavy_box.position.tiles[h_adj].terrain_id = 0;
        place_city(heavy_box, 0, h_tgt, 0, 3, 0, 1);
        place_unit(heavy_box, 0, h_tgt, 0, 140, 0);
        place_unit(heavy_box, 1, h_adj, heavy_defs.armies.size() - 1, 140, 0);
        const auto vis_h = compute_theater_visibility(heavy_box.position, heavy_defs, 0);
        theater_search::ReachabilityCache rc_h(heavy_box.position, heavy_defs, vis_h, 3);
        expect(rc_h.route(h_adj, h_tgt).turns == 99,
               "Range 2..2 heavy artillery stuck at distance 1 must not report a legal distance-1 firing route");

        // Friendly reserve cross-water standoff vs same-landmass traffic-jammed standoff:
        auto fr_gap = sea_gap;
        fr_gap.position.tiles[south_back].unit.reset();
        place_unit(fr_gap, 0, south_back, 0, 120, 0); // friendly infantry trapped across water from own city
        const auto vis_fr = compute_theater_visibility(fr_gap.position, defs, 0);
        theater_search::ReachabilityCache rc_fr(fr_gap.position, defs, vis_fr, 3);
        expect(rc_fr.route(south_back, target_city).turns == 99,
               "Friendly range-1 reserve trapped across 1 sea hex must not claim distance-2 relief across water");
        const int north_res = 4 * 16 + 11; // distance 3 on SAME dry landmass; marches to distance 2 behind friendly ring
        for (int nb : fr_gap.position.grid.neighbors(target_city)) {
            if (nb >= 0 && fr_gap.position.tiles[static_cast<std::size_t>(nb)].terrain_id != 1 &&
                !fr_gap.position.tiles[static_cast<std::size_t>(nb)].unit) {
                place_unit(fr_gap, 0, nb, 0, 100, 0);
            }
        }
        place_unit(fr_gap, 0, north_res, 0, 120, 0);
        const auto vis_jam = compute_theater_visibility(fr_gap.position, defs, 0);
        theater_search::ReachabilityCache rc_jam(fr_gap.position, defs, vis_jam, 3);
        expect(rc_jam.route(north_res, target_city).turns == 1,
               "Friendly reserve on same landmass behind a visibly occupied ring must retain distance-2 relief route");

        // 12. Wave 15 hardening:
        //     (a) P1-1: Three friendly-held islands in one sector — anchor physical component MUST always equal
        //         declared sf.land_component (never mix a 3rd island's city anchor with a different forced_comp).
        //     (b) P1-2: Observed privateer (range 1..1) and boxed heavy gun (range 2..2) MUST preserve exact observed
        //         weapon range in TheaterContact -> PropagatedContact -> route_virtual.
        //     (c) P1-3: Unembarked range-1..2 field artillery across impassable water MUST NOT claim relief ETA 1 to a
        //         friendly city on the opposite shore.
        //     (d) P2-1: Friendly overland relief reserve MUST fall back to a valid distance-2 stop when a preferred
        //         distance-1 corridor behind occupied tiles fails turn-stop validation.
        {
            // (a) Three friendly-held islands:
            auto tri_own = tri;
            tri_own.position.countries.at(0).observed_contacts.clear();
            place_city(tri_own, 0, 87, 0, 5, 0, 1); // High-value city on Island C (3rd friendly island)
            place_unit(tri_own, 1, 283, 0, 80, 0);  // Visible enemy on Island B
            const auto lc_to = compute_dry_land_components(tri_own.position);
            const auto tr_to = evaluate_theater_joint_tree(tri_own.position, defs, tri_own.battle, 0);
            expect(!tr_to.summaries.empty(), "Three-friendly-island sector must produce a summary");
            for (int k = 0; k < tr_to.summaries[0].subfront_count; ++k) {
                const auto& sf = tr_to.summaries[0].subfronts[static_cast<std::size_t>(k)];
                const int phys = (sf.anchor_tile >= 0 &&
                                  tri_own.position.tiles[static_cast<std::size_t>(sf.anchor_tile)].terrain_id != 1)
                                     ? lc_to[static_cast<std::size_t>(sf.anchor_tile)]
                                     : -1;
                expect(sf.land_component == phys,
                       "Subfront declared land_component must strictly equal the physical component of anchor_tile");
            }

            // (b) Observed range 1..1 privateer & range 2..2 heavy gun in fog:
            auto naval_defs = defs;
            const std::size_t priv_idx = naval_defs.armies.size();
            naval_defs.armies.push_back({14, ArmyCategory::navy, 0, 22, 30, 3, 1, 1, 125, 3, 8}); // range 1..1 privateer
            auto priv_game = make_grid_state(16, 8, {40});
            priv_game.battle.round = 5;
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 4; ++x) {
                    auto& sea = priv_game.position.tiles[static_cast<std::size_t>(y * 16 + x)];
                    sea.terrain_id = 1;
                    sea.country.reset();
                }
            }
            const int inland_city = 4 * 16 + 5; // 1 hex inland from coast col 4 -> distance 2 from nearest sea col 3
            const int sea_spot = 4 * 16 + 3;    // nearest sea hex, distance 2 from inland_city
            place_city(priv_game, 0, inland_city, 0, 3, 0, 1);
            place_unit(priv_game, 0, inland_city, 0, 150, 0);
            const auto priv_id = place_unit(priv_game, 1, sea_spot, priv_idx, 114, 0);
            const auto vis_r5 = compute_theater_visibility(priv_game.position, naval_defs, 0);
            expect(vis_r5[sea_spot] > 0, "Privateer must be publicly sighted on R5");
            const auto bel_r5 = build_theater_belief_state(priv_game.position, naval_defs, priv_game.battle, 0, vis_r5);
            expect(bel_r5.updated_contacts.contains(priv_id) &&
                       bel_r5.updated_contacts.at(priv_id).min_range == 1 &&
                       bel_r5.updated_contacts.at(priv_id).max_range == 1,
                   "Public sighting of range 1..1 privateer must persist exact min_range=1, max_range=1 on TheaterContact");
            theater_search::ReachabilityCache rc_priv(priv_game.position, naval_defs, vis_r5, 4);
            expect(rc_priv.route_attack(sea_spot, inland_city).turns == 99 &&
                       rc_priv.route_virtual(sea_spot, inland_city, 1, ArmyCategory::navy, 3, false, true, 1, 1).turns == 99,
                   "Both live and virtual observed range-1..1 privateer must return ETA 99 against 1-hex-inland city");
            expect(rc_priv.route_virtual(sea_spot, inland_city, 1, ArmyCategory::navy, 3, false, true, 1, 2).turns == 1,
                   "Observed range-1..2 warship virtual control must validly reach 1-hex-inland city at distance 2");
            expect(rc_h.route_virtual(h_adj, h_tgt, 1, ArmyCategory::artillery, 6, false, true, 2, 2).turns == 99,
                   "Observed range-2..2 heavy artillery virtual contact stuck at distance 1 must return ETA 99");

            // (c) P1-3: Unembarked range-1..2 field artillery across water MUST NOT commit to defend friendly city!
            auto fr_art = sea_gap;
            fr_art.position.tiles[south_back].unit.reset();
            place_unit(fr_art, 0, south_back, 2, 120, 0); // friendly range-1..2 field artillery across 1 sea hex
            const auto vis_fa = compute_theater_visibility(fr_art.position, defs, 0);
            theater_search::ReachabilityCache rc_fa(fr_art.position, defs, vis_fa, 3);
            expect(rc_fa.route(south_back, target_city).turns == 99 &&
                       rc_fa.route_attack(south_back, target_city).turns == 99,
                   "Unembarked field artillery trapped across water must NEVER report a relief route to a friendly city");

            // (d) P2-1: Overland relief fallback when preferred distance-1 stop behind blockers fails turn-stop validation!
            auto q_game = make_grid_state(10, 5, {23});
            for (int i = 0; i < q_game.position.grid.tile_count(); ++i) {
                auto& t = q_game.position.tiles[static_cast<std::size_t>(i)];
                t.terrain_id = 1;
                t.country.reset();
            }
            // Narrow 1-hex land corridor: 19 - 20 - 21 - 22 - 23 - 24 (row 2, cols 9? No, row 2 cols 1..6 = 21..26).
            const int c0 = 21, c1 = 22, c2 = 23, c3 = 24, c4 = 25, c5 = 26;
            for (int tid : {c0, c1, c2, c3, c4, c5}) {
                q_game.position.tiles[static_cast<std::size_t>(tid)].terrain_id = 0;
                q_game.position.tiles[static_cast<std::size_t>(tid)].movement_cost = 3;
            }
            auto q_defs = defs;
            q_defs.terrain_movement[0] = 3;
            q_defs.armies[0].movement = 6; // exactly 2 hexes/turn (cost 3 each): c0->c1->c2 in 1 turn, cannot stop on c3/c4!
            place_city(q_game, 0, c4, 0, 3, 0, 1);
            place_unit(q_game, 0, c4, 0, 120, 0); // friendly city garrison at c4
            place_unit(q_game, 0, c3, 0, 120, 0); // friendly blocker at c3
            place_unit(q_game, 0, c0, 0, 120, 0); // friendly infantry reserve at c0 (can stop at c2 in 1 turn; c5 open behind!)
            const auto vis_q = compute_theater_visibility(q_game.position, q_defs, 0);
            theater_search::ReachabilityCache rc_q(q_game.position, q_defs, vis_q, 4);
            const auto r_q = rc_q.route(c0, c4);
            expect(r_q.turns == 1 && !r_q.tiles.empty() && r_q.tiles.back() == c2,
                   "Friendly overland reserve must fall back to valid 1-turn relief stop c2 when c5 fails turn-stop validation");
        }

        // 13) Wave 16 hardening (all Wave 15 contract audit closures):
        //     (a) P1-1: Unembarked allied land units on a disconnected island never credit sf.allied_strength across water;
        //     (b) P2-1 & P2-3: Save validation rejects 2..0 / 16..0 and losslessly preserves catalog-accepted 0..0 & 1..17;
        //     (c) P2-2: Full 64-bit tile dominance selects stronger overlapping contact even above INT_MAX/1000;
        //     (d) P3-1: Belief cache key includes catalog army minimum_range/maximum_range (no stale large-map entry).
        {
            // (a) P1-1: Disconnected allied infantry must NOT credit subfront allied_strength across water!
            auto ally_g = make_grid_state(16, 10, {4 * 16 + 2});
            for (int i = 0; i < ally_g.position.grid.tile_count(); ++i) {
                auto& t = ally_g.position.tiles[static_cast<std::size_t>(i)];
                t.terrain_id = 1;
                t.country.reset();
            }
            CombatCountrySnapshot ally_c{1, true, 0.0f};
            ally_c.name = "por";
            ally_c.army_country_name = "por";
            ally_c.resources = {300, 100, 300};
            ally_g.position.countries.emplace(2, ally_c);
            for (int y = 3; y <= 5; ++y) {
                for (int x = 1; x <= 3; ++x) ally_g.position.tiles[static_cast<std::size_t>(y * 16 + x)].terrain_id = 0;
                for (int x = 10; x <= 12; ++x) ally_g.position.tiles[static_cast<std::size_t>(y * 16 + x)].terrain_id = 0;
            }
            const int own_isl = 4 * 16 + 2;
            const int own_ally_same = 4 * 16 + 3;
            const int foe_isl = 4 * 16 + 1;
            const int off_ally = 4 * 16 + 11; // disconnected island!
            place_city(ally_g, 0, own_isl, 0, 3, 0, 1);
            place_unit(ally_g, 0, own_isl, 0, 140, 0);
            place_unit(ally_g, 1, foe_isl, 0, 120, 0);
            place_unit(ally_g, 2, off_ally, 0, 350, 0); // unembarked allied infantry on disconnected island
            const auto vis_al = compute_theater_visibility(ally_g.position, defs, 0);
            const auto lc_al = compute_dry_land_components(ally_g.position);
            ScsaSectorInput sin_al{};
            sin_al.sector = 0;
            sin_al.intel_confidence = 100;
            const std::vector<ScsaOwnUnit> own_u{{own_isl, 0, 1, 140, 140, ArmyCategory::infantry, OrdnanceId::none, false, false}};
            const std::vector<ScsaFriendlyCity> own_c{{own_isl, 0, 80, 120, true}};
            const std::vector<ScsaEnemyUnit> foes_al{{foe_isl, 0, 2, 120, 120, ArmyCategory::infantry, true, false}};
            const std::vector<ScsaAlliedUnit> disconn_only{{off_ally, 350, ArmyCategory::infantry, false}};
            const auto p_disconn = partition_sector_scsa_subfronts(
                ally_g.position, defs, ally_g.battle, 0, vis_al, lc_al, sin_al, own_u, own_c, foes_al, {}, disconn_only);
            expect(p_disconn.subfronts[0].allied_strength == 0,
                   "Unembarked allied infantry on disconnected island must contribute 0 allied_strength");
            const std::vector<ScsaAlliedUnit> mixed_allies{
                {off_ally, 350, ArmyCategory::infantry, false},
                {own_ally_same, 110, ArmyCategory::infantry, false},
                {off_ally, 90, ArmyCategory::infantry, true},
            };
            const auto p_mixed = partition_sector_scsa_subfronts(
                ally_g.position, defs, ally_g.battle, 0, vis_al, lc_al, sin_al, own_u, own_c, foes_al, {}, mixed_allies);
            expect(p_mixed.subfronts[0].allied_strength == 200,
                   "Same-island and embarked allies must contribute (110+90=200) while disconnected dry ally contributes 0");

            // (b) P2-1 & P2-3: Validation rejects 2..0 / 16..0 and preserves catalog-accepted 0..0 & 1..17!
            {
                auto bad = make_grid_state(8, 6, {10});
                bad.position.player_sector = 0;
                bad.battle.round = 6;
                bad.position.countries.at(0).observed_contacts[1] =
                    TheaterContact{1, 10, 100, 5, 3, 3, false, -1, 0, 0, 2, 0};
                bool threw_contact = false;
                try {
                    validate_game_state(bad, defs);
                } catch (const std::exception& e) {
                    threw_contact = std::string(e.what()).find("Invalid last observed theater contact") != std::string::npos;
                }
                expect(threw_contact, "validate_game_state must reject malformed contact range 2..0");

                auto custom_defs = defs;
                auto a00 = custom_defs.armies[0];
                a00.movement = 2;
                a00.minimum_range = 0;
                a00.maximum_range = 0;
                const std::size_t idx00 = custom_defs.armies.size();
                custom_defs.armies.push_back(a00);
                auto a17 = custom_defs.armies[0];
                a17.movement = 2;
                a17.minimum_range = 1;
                a17.maximum_range = 17;
                const std::size_t idx17 = custom_defs.armies.size();
                custom_defs.armies.push_back(a17);

                auto rg = make_grid_state(14, 8, {16});
                rg.position.player_sector = 0;
                rg.battle.round = 5;
                place_unit(rg, 0, 16, 0, 120, 0);
                place_unit(rg, 0, 16 + 10, 0, 120, 0);
                const auto u00 = place_unit(rg, 1, 17, idx00, 100, 0);
                const auto u17 = place_unit(rg, 1, 16 + 9, idx17, 100, 0);
                const auto v5 = compute_theater_visibility(rg.position, custom_defs, 0);
                const auto b5 = build_theater_belief_state(rg.position, custom_defs, rg.battle, 0, v5);
                expect(b5.updated_contacts.at(u00).min_range == 0 && b5.updated_contacts.at(u00).max_range == 0 &&
                           b5.updated_contacts.at(u17).min_range == 1 && b5.updated_contacts.at(u17).max_range == 17,
                       "Public observation must record exact catalog-accepted 0..0 and 1..17 without clamping");
                rg.position.countries.at(0).observed_contacts = b5.updated_contacts;
                rg.battle.round = 6;
                rg.position.tiles[16].unit.reset();
                rg.position.tiles[16 + 10].unit.reset();
                const auto rt = decode_game_save(encode_game_save(rg, 3, custom_defs), rg.content_id, custom_defs).state;
                const auto v6 = compute_theater_visibility(rt.position, custom_defs, 0);
                const auto b6 = build_theater_belief_state(rt.position, custom_defs, rt.battle, 0, v6);
                const auto q00 = query_epistemic_tile(rt.position, custom_defs, 0, v6, &b6, 17, 6);
                const auto q17 = query_epistemic_tile(rt.position, custom_defs, 0, v6, &b6, 16 + 9, 6);
                expect(q00.has_hostile_unit && q00.min_range == 0 && q00.max_range == 0,
                       "Observed 0..0 contact must remain 0..0 in fog tile view (never widened to 1..2)");
                expect(q17.has_hostile_unit && q17.min_range == 1 && q17.max_range == 17,
                       "Observed 1..17 contact must remain 1..17 after v28 save/load and DBN propagation");
            }

            // (c) P2-2: 64-bit tile dominance prevents weaker huge contact overwriting stronger huge contact!
            {
                auto sat_g = make_grid_state(12, 8, {40});
                sat_g.battle.round = 6;
                for (int y = 2; y <= 4; ++y) {
                    for (int x = 4; x <= 7; ++x) {
                        auto& sea = sat_g.position.tiles[static_cast<std::size_t>(y * 12 + x)];
                        sea.terrain_id = 1;
                        sea.country.reset();
                    }
                }
                const int t_priv = 3 * 12 + 5;
                const int t_ship = 3 * 12 + 6;
                sat_g.position.countries.at(0).observed_contacts[1] =
                    TheaterContact{1, t_priv, 160'000'000, 5, static_cast<std::int8_t>(ArmyCategory::navy), 3, false, -1, 0, 0, 1, 1};
                sat_g.position.countries.at(0).observed_contacts[2] =
                    TheaterContact{1, t_ship, 80'000'000, 5, static_cast<std::int8_t>(ArmyCategory::navy), 3, false, -1, 0, 0, 1, 2};
                const std::vector<std::uint8_t> no_vis(static_cast<std::size_t>(sat_g.position.grid.tile_count()), 0);
                const auto b_sat = build_theater_belief_state(sat_g.position, defs, sat_g.battle, 0, no_vis);
                const auto q_priv = query_epistemic_tile(sat_g.position, defs, 0, no_vis, &b_sat, t_priv, 6);
                expect(q_priv.has_hostile_unit && q_priv.min_range == 1 && q_priv.max_range == 1,
                       "Dominant 160M privateer (1..1) must win 64-bit tile dominance over weaker 80M warship (1..2)");
            }

            // (d) P3-1: Catalog-only range mutation must invalidate the LIVE large-map belief cache inside plan_ai_action!
            {
                auto lg = make_grid_state(72, 64, {10 * 72 + 10}); // 4,608 tiles (> 4,096 cache threshold)
                lg.battle.round = 5;
                lg.position.player_sector = 0;
                lg.position.delegated_turn = true;
                place_unit(lg, 0, 10 * 72 + 10, 0, 120, 0);
                const auto foe_id = place_unit(lg, 1, 10 * 72 + 11, 3, 100, 0);
                auto d_11 = defs;
                d_11.armies[3].minimum_range = 1;
                d_11.armies[3].maximum_range = 1;
                auto d_12 = d_11;
                d_12.armies[3].maximum_range = 2;
                auto d_02 = d_12;
                d_02.armies[3].minimum_range = 0;
                auto d_mov = d_11;
                d_mov.armies[3].movement += 2;
                auto d_cat = d_11;
                d_cat.armies[3].category = ArmyCategory::artillery;

                auto check_live_cache = [&](const CombatDefinitions& d, int exp_min, int exp_max, int exp_mov,
                                            ArmyCategory exp_cat, const char* step) {
                    (void)plan_ai_action(lg.position, d, lg.battle, 0, lg.bounds, lg.platform_random, AiPolicy::enhanced);
                    const auto* live = last_ai_plan_cached_belief();
                    const std::string m1 = std::string("Live plan_ai_action cache must populate belief at ") + step;
                    expect(live != nullptr && live->updated_contacts.contains(foe_id), m1.c_str());
                    const auto& c = live->updated_contacts.at(foe_id);
                    const std::string m2 = std::string("Live plan_ai_action cache stale at ") + step;
                    expect(c.min_range == exp_min && c.max_range == exp_max && c.movement == exp_mov &&
                               c.category == static_cast<std::int8_t>(exp_cat),
                           m2.c_str());
                };
                const int base_mov = d_11.armies[3].movement;
                const auto base_cat = d_11.armies[3].category;
                // Every transition mutates exactly ONE catalog field in isolation so all 4 single-field mutants die.
                check_live_cache(d_11, 1, 1, base_mov, base_cat, "1..1 initial");
                check_live_cache(d_12, 1, 2, base_mov, base_cat, "1..2 isolated max_range change");
                check_live_cache(d_02, 0, 2, base_mov, base_cat, "0..2 isolated min_range change");
                check_live_cache(d_11, 1, 1, base_mov, base_cat, "1..1 reset before movement");
                check_live_cache(d_mov, 1, 1, base_mov + 2, base_cat, "isolated movement change");
                check_live_cache(d_11, 1, 1, base_mov, base_cat, "1..1 reset before category");
                check_live_cache(d_cat, 1, 1, base_mov, ArmyCategory::artillery, "isolated category change");
                check_live_cache(d_11, 1, 1, base_mov, base_cat, "1..1 final restore");
            }

            // Section 14 (Wave 17): Sea-anchor/blocked-transport allies, offensive island ally,
            // coalition stranded enemy, 3rd-island forward score, legacy v27 wire domain, and INT_MAX range safety.
            {
                // (a) P1-1: Sea-anchor SCSA defense excludes dry infantry & blocked transports, credits reachable ship.
                {
                    auto sea_g = make_grid_state(12, 6, {2 * 12 + 2});
                    sea_g.position.player_sector = -1;
                    // Add ally country 2 allied with 0.
                    CombatCountrySnapshot sea_ally_c = sea_g.position.countries.at(0);
                    sea_ally_c.relationship_group = sea_g.position.countries.at(0).relationship_group;
                    sea_ally_c.local_player = false;
                    sea_g.position.countries[2] = sea_ally_c;
                    sea_g.position.diplomacy[make_diplomatic_key(0, 2)].status = DiplomaticStatus::allied;
                    sea_g.position.diplomacy[make_diplomatic_key(2, 1)].status = DiplomaticStatus::war;
                    // Make rows 0..3 open sea except dry island at (1, 10) for stranded allies.
                    for (int t = 0; t < 12 * 6; ++t) {
                        sea_g.position.tiles[static_cast<std::size_t>(t)].terrain_id = 1;
                        sea_g.position.tiles[static_cast<std::size_t>(t)].country.reset();
                        sea_g.position.tiles[static_cast<std::size_t>(t)].construction.reset();
                    }
                    const int sea_anchor = 2 * 12 + 2;
                    place_unit(sea_g, 0, sea_anchor, 3, 200, 0); // Own navy at sea anchor
                    const int island = 1 * 12 + 10;
                    sea_g.position.tiles[static_cast<std::size_t>(island)].terrain_id = 0;
                    sea_g.position.tiles[static_cast<std::size_t>(island)].country = 2;
                    place_unit(sea_g, 2, island, 0, 330, 0); // Unreachable dry allied infantry on distant island
                    // Blocked transport surrounded by inactive water tiles at (4, 10)
                    const int trapped_t = 4 * 12 + 10;
                    sea_g.position.tiles[static_cast<std::size_t>(trapped_t)].terrain_id = 0;
                    for (int nb : sea_g.position.grid.neighbors(trapped_t)) {
                        if (nb >= 0) sea_g.position.tiles[static_cast<std::size_t>(nb)].active = false;
                    }
                    place_unit(sea_g, 2, trapped_t, 0, 330, 0);
                    sea_g.position.tiles[static_cast<std::size_t>(trapped_t)].unit->transported = true;
                    // Reachable allied ship at (2, 5) (3 hexes from sea anchor)
                    const int ship_t = 2 * 12 + 5;
                    place_unit(sea_g, 2, ship_t, 3, 180, 0);

                    const auto vis = compute_theater_visibility(sea_g.position, defs, 0);
                    const auto lc = compute_dry_land_components(sea_g.position);
                    theater_search::ReachabilityCache routes(sea_g.position, defs, vis, 4);
                    ScsaSectorInput sec_in{0, 100, false, false, -1, false};
                    std::vector<ScsaOwnUnit> owns{{sea_anchor, 0, 1, 200, 200, ArmyCategory::navy, OrdnanceId::none, false, false}};
                    std::vector<ScsaAlliedUnit> als{
                        {island, 330, ArmyCategory::infantry, false},
                        {trapped_t, 330, ArmyCategory::infantry, true},
                        {ship_t, 180, ArmyCategory::navy, false},
                    };
                    const auto p = partition_sector_scsa_subfronts(
                        sea_g.position, defs, sea_g.battle, 0, vis, lc, sec_in, owns, {}, {}, {}, als, &routes);
                    expect(p.subfronts[0].land_component == -1 && p.subfronts[0].allied_strength == 180,
                           "Sea-anchor SCSA must exclude dry island & blocked transport allies and keep reachable ship (180)");
                }

                // (b) P2-2: Legacy v27 wire domain strictly rejects -1..-1, 1..17, 127..127 and accepts 0..0 (as -1..-1) & 1..16.
                {
                    auto gs = make_grid_state(6, 4, {0});
                    gs.battle.round = 6;
                    gs.position.player_sector = 0;
                    gs.content_id = "w17-v27-test";
                    gs.position.countries.at(0).observed_contacts[1] = TheaterContact{
                        1, 2, 100, 5, static_cast<std::int8_t>(ArmyCategory::infantry), 2, false, -1, 0, 0,
                        0x11223344, 0x55667788};
                    const auto v28_bytes = encode_game_save(gs, 1, defs);
                    const std::array<std::byte, 8> needle{
                        std::byte{0x44}, std::byte{0x33}, std::byte{0x22}, std::byte{0x11},
                        std::byte{0x88}, std::byte{0x77}, std::byte{0x66}, std::byte{0x55}};
                    const auto it = std::search(v28_bytes.begin(), v28_bytes.end(), needle.begin(), needle.end());
                    expect(it != v28_bytes.end(), "Must locate sentinel v28 contact range bytes");
                    const auto pos = static_cast<std::size_t>(std::distance(v28_bytes.begin(), it));

                    auto make_v27 = [&](std::int8_t lo, std::int8_t hi) {
                        std::vector<std::byte> out;
                        out.reserve(v28_bytes.size() - 6);
                        out.insert(out.end(), v28_bytes.begin(), v28_bytes.begin() + static_cast<std::ptrdiff_t>(pos));
                        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(lo)));
                        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(hi)));
                        out.insert(out.end(), v28_bytes.begin() + static_cast<std::ptrdiff_t>(pos + 8), v28_bytes.end() - 4);
                        // Patch version at offset 8 from 28 -> 27 (little-endian uint32).
                        out[8] = std::byte{27};
                        out[9] = std::byte{0};
                        out[10] = std::byte{0};
                        out[11] = std::byte{0};
                        // Recompute IEEE CRC-32 trailer.
                        std::uint32_t crc = 0xffffffffu;
                        for (auto b : out) {
                            crc ^= std::to_integer<std::uint32_t>(b);
                            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
                        }
                        crc = ~crc;
                        for (int k = 0; k < 4; ++k) out.push_back(static_cast<std::byte>((crc >> (8 * k)) & 0xffu));
                        return out;
                    };

                    const auto ok00 = decode_game_save(make_v27(0, 0), "w17-v27-test", defs);
                    expect(ok00.state.position.countries.at(0).observed_contacts.at(1).min_range == -1 &&
                               ok00.state.position.countries.at(0).observed_contacts.at(1).max_range == -1,
                           "Legacy v27 0..0 must map to unknown (-1..-1)");
                    const auto ok16 = decode_game_save(make_v27(1, 16), "w17-v27-test", defs);
                    expect(ok16.state.position.countries.at(0).observed_contacts.at(1).min_range == 1 &&
                               ok16.state.position.countries.at(0).observed_contacts.at(1).max_range == 16,
                           "Legacy v27 1..16 must load cleanly");

                    for (const auto& [bad_lo, bad_hi] :
                         std::array<std::pair<int, int>, 5>{{{-1, -1}, {1, 17}, {127, 127}, {2, 0}, {16, 0}}}) {
                        bool rejected = false;
                        try {
                            (void)decode_game_save(make_v27(static_cast<std::int8_t>(bad_lo),
                                                            static_cast<std::int8_t>(bad_hi)),
                                                   "w17-v27-test", defs);
                        } catch (const SaveError&) {
                            rejected = true;
                        }
                        expect(rejected, "Legacy v27 must reject out-of-domain contact range bytes");
                    }
                }

                // (c) P2-3: Unused catalog entry with INT_MAX maximum_range must NOT overflow or lose adjacent attack.
                {
                    auto tg = make_grid_state(14, 7, {3 * 14 + 5});
                    tg.position.city_industry = false;
                    tg.position.player_sector = -1;
                    const int src = 3 * 14 + 5; // tile 47
                    const int dst = 3 * 14 + 6; // tile 48
                    place_unit(tg, 0, src, 0, 120, 0);
                    place_unit(tg, 1, dst, 0, 100, 0);
                    auto d_huge = defs;
                    ArmyDefinition unused = d_huge.armies[0];
                    unused.minimum_range = 1;
                    unused.maximum_range = std::numeric_limits<int>::max();
                    d_huge.armies.push_back(unused);
                    const AiUnitRequest req{src, {AiCategory::attack, AiCategory::tactical_move}};
                    const auto plan = plan_ai_engagement(tg.position, d_huge, 0, tg.bounds, req, nullptr);
                    const int plan_tgt = plan ? (plan->kind == AiPlanKind::attack ? plan->intermediate : plan->destination) : -1;
                    expect(plan.has_value() && plan_tgt == dst &&
                               (plan->kind == AiPlanKind::attack || plan->kind == AiPlanKind::move_attack),
                           "plan_ai_engagement must preserve legal adjacent attack 47->48 even with INT_MAX unused catalog range");
                }

                // (d) P1-2: Disconnected island ally must NOT redirect offensive target selection (104 vs 110).
                {
                    auto og = make_grid_state(20, 12, {5 * 20 + 7});
                    og.position.player_sector = -1;
                    og.battle.round = 12;
                    CombatCountrySnapshot ally2 = og.position.countries.at(0);
                    ally2.local_player = false;
                    og.position.countries[2] = ally2;
                    og.position.diplomacy[make_diplomatic_key(0, 2)].status = DiplomaticStatus::allied;
                    og.position.diplomacy[make_diplomatic_key(2, 1)].status = DiplomaticStatus::war;
                    // Row 5 (100..119) is dry land with two symmetric enemy objectives at 104 and 110, own HQ at 107.
                    // Rows 6..11 are sea except isolated dry island at 206 (10, 6) -> distance 5 from 110!
                    for (int y = 6; y < 12; ++y) {
                        for (int x = 0; x < 20; ++x) {
                            auto& cell = og.position.tiles[static_cast<std::size_t>(y * 20 + x)];
                            cell.terrain_id = 1;
                            cell.country.reset();
                        }
                    }
                    place_city(og, 0, 107, 0, 2);
                    place_unit(og, 0, 107, 0, 200, 0);
                    place_city(og, 1, 104, 0, 2, -1, 1);
                    place_city(og, 1, 110, 0, 2, -1, 1);
                    const auto base_plan = evaluate_theater_joint_tree(og.position, defs, og.battle, 0);
                    expect(base_plan.chosen() != nullptr && !base_plan.chosen()->directives.empty(),
                           "Offensive island baseline must produce a chosen directive");
                    const int base_tgt = base_plan.chosen()->directives.at(0).target;

                    const int iso_island = 10 * 20 + 10; // tile 210: sea-separated island, dist 5 from 110!
                    og.position.tiles[static_cast<std::size_t>(iso_island)].terrain_id = 0;
                    place_unit(og, 2, iso_island, 0, 90, 0);
                    const auto with_ally = evaluate_theater_joint_tree(og.position, defs, og.battle, 0);
                    expect(with_ally.chosen() != nullptr && with_ally.chosen()->directives.at(0).target == base_tgt,
                           "Disconnected island ally must not redirect offensive target selection");
                }

                // (e) P1-3: Stranded offshore melee enemy (ETA 99) must NOT trigger a coalition defense request.
                {
                    auto cg = make_grid_state(20, 10, {4 * 20 + 6});
                    cg.position.player_sector = -1;
                    cg.battle.round = 8;
                    CombatCountrySnapshot ally2 = cg.position.countries.at(0);
                    ally2.local_player = false;
                    ally2.name = "por";
                    ally2.army_country_name = "por";
                    cg.position.countries[2] = ally2;
                    cg.position.diplomacy[make_diplomatic_key(0, 2)].status = DiplomaticStatus::allied;
                    cg.position.diplomacy[make_diplomatic_key(0, 2)].trust = 80;
                    cg.position.diplomacy[make_diplomatic_key(2, 1)].status = DiplomaticStatus::war;
                    // Row 5..9 sea except isolated island at (6, 8) = tile 128, dist 2 from allied city 88 (4, 8).
                    for (int y = 5; y < 10; ++y) {
                        for (int x = 0; x < 20; ++x) {
                            auto& cell = cg.position.tiles[static_cast<std::size_t>(y * 20 + x)];
                            cell.terrain_id = 1;
                            cell.country.reset();
                        }
                    }
                    const int own_city = 4 * 20 + 5; // 85
                    const int own_unit_t = 4 * 20 + 6; // 86
                    const int allied_city = 4 * 20 + 8; // 88
                    const int stranded_island = 6 * 20 + 8; // 128
                    place_city(cg, 0, own_city, 0, 3, 0, 1);
                    place_unit(cg, 0, own_unit_t, 0, 160, 0);
                    place_city(cg, 2, allied_city, 0, 3, -1, 1);
                    place_unit(cg, 2, allied_city, 0, 50, 0);
                    cg.position.countries.at(2).theater_directives[0] =
                        TheaterDirective{0, FrontMission::defend, allied_city, 80, {}, 8, 8, {}, {}, 0};
                    cg.position.tiles[static_cast<std::size_t>(stranded_island)].terrain_id = 0;
                    place_unit(cg, 1, stranded_island, 0, 120, 0);
                    const auto res_coal = evaluate_theater_joint_tree(cg.position, defs, cg.battle, 0);
                    expect(res_coal.chosen() != nullptr && res_coal.chosen()->directives.at(0).target != allied_city,
                           "Stranded offshore melee enemy (ETA 99) must not trigger coalition defense of allied city");
                }

                // (f) P2-1: Third-island local ally must not re-enter forward-model sector allied_strength.
                {
                    auto fg = make_grid_state(16, 12, {2 * 16 + 2});
                    fg.position.player_sector = -1;
                    fg.battle.round = 10;
                    CombatCountrySnapshot ally2 = fg.position.countries.at(0);
                    ally2.local_player = false;
                    fg.position.countries[2] = ally2;
                    fg.position.diplomacy[make_diplomatic_key(0, 2)].status = DiplomaticStatus::allied;
                    fg.position.diplomacy[make_diplomatic_key(2, 1)].status = DiplomaticStatus::war;
                    for (int t = 0; t < 16 * 12; ++t) {
                        fg.position.tiles[static_cast<std::size_t>(t)].terrain_id = 1;
                        fg.position.tiles[static_cast<std::size_t>(t)].country.reset();
                    }
                    // Island 0 (primary dry subfront): (2,2)-(2,4)
                    for (int x = 2; x <= 4; ++x) fg.position.tiles[static_cast<std::size_t>(2 * 16 + x)].terrain_id = 0;
                    place_city(fg, 0, 2 * 16 + 2, 0, 4, 0, 1);
                    place_unit(fg, 0, 2 * 16 + 2, 0, 500, 0);
                    place_unit(fg, 1, 2 * 16 + 4, 0, 700, 0);
                    // Island 1 (secondary dry subfront): (2,10)-(2,12)
                    for (int x = 10; x <= 12; ++x) fg.position.tiles[static_cast<std::size_t>(2 * 16 + x)].terrain_id = 0;
                    place_city(fg, 0, 2 * 16 + 10, 0, 3, -1, 1);
                    place_unit(fg, 0, 2 * 16 + 10, 0, 280, 0);
                    // Island 2 (third island): (9,2)-(9,4), threatened city with huge local ally (1800)
                    for (int x = 2; x <= 4; ++x) fg.position.tiles[static_cast<std::size_t>(9 * 16 + x)].terrain_id = 0;
                    place_city(fg, 0, 9 * 16 + 2, 0, 1, -1, 1);
                    place_unit(fg, 1, 9 * 16 + 3, 0, 40, 0);
                    place_unit(fg, 2, 9 * 16 + 4, 0, 1800, 0);
                    const auto without_3rd = [&]() {
                        auto copy = fg;
                        copy.position.tiles[static_cast<std::size_t>(9 * 16 + 4)].unit.reset();
                        return evaluate_theater_joint_tree(copy.position, defs, copy.battle, 0);
                    }();
                    const auto with_3rd = evaluate_theater_joint_tree(fg.position, defs, fg.battle, 0);
                    expect(with_3rd.chosen() != nullptr && without_3rd.chosen() != nullptr &&
                               with_3rd.candidates.at(0).total_score == without_3rd.candidates.at(0).total_score &&
                               with_3rd.chosen()->directives.at(0).target ==
                                   without_3rd.chosen()->directives.at(0).target,
                           "Third-island local ally must not bleed into sector forward-model scores");
                }

                // (g) Wave 18: INT_MAX maximum_range in ai_oep_tactics (foe/helper) & ai_coastal (clamped, no hang).
                {
                    auto rg = make_grid_state(18, 8, {59});
                    rg.position.player_sector = 0;
                    rg.position.grid.wrap_east_west = false;
                    auto rd = defs;
                    rd.armies[1].maximum_range = std::numeric_limits<std::int32_t>::max();
                    rd.armies[2].maximum_range = std::numeric_limits<std::int32_t>::max();
                    rd.armies[3].maximum_range = std::numeric_limits<std::int32_t>::max();
                    const std::vector<std::uint8_t> vis(rg.position.tiles.size(), 1);
                    place_city(rg, 0, 57, 0, 3, 0, 1);
                    place_unit(rg, 0, 59, 0, 110, 0);
                    place_unit(rg, 0, 57, 2, 120, 0);
                    rg.position.tiles[57].unit->attack_blocked = true;
                    place_unit(rg, 1, 63, 1, 90, 0);
                    FrontOrder ord{};
                    ord.mission = FrontMission::advance;
                    ord.target = 61;
                    const auto tiers = classify_unit_tiers(rg.position, rd, 0, rg.bounds, &ord, vis);
                    expect(!tiers.empty(), "classify_unit_tiers must handle INT_MAX foe/helper ranges safely");

                    auto cg = make_grid_state(18, 8, {59});
                    cg.position.grid.wrap_east_west = false;
                    for (auto& tile : cg.position.tiles) tile.terrain_id = 1;
                    place_unit(cg, 0, 59, 3, 140, 0);
                    place_unit(cg, 1, 60, 1, 90, 0);
                    place_city(cg, 1, 60, 3, 2, 1, 1);
                    cg.position.tiles[58].country = 0;
                    FrontOrder cord{};
                    cord.mission = FrontMission::advance;
                    cord.target = 60;
                    cord.expedition_ship = cg.position.tiles[59].unit->identity;
                    const std::vector<int> lands{59, 58, 77};
                    const auto ca = coastal_assignment(cg.position, rd, 0, 59, cord, lands, vis);
                    expect(ca.has_value(), "coastal_assignment must clamp INT_MAX naval range without hanging");
                }

                // (h) Wave 18: ReachabilityCache route() must prioritize 2-turn primary adj tile over 1-turn standoff.
                {
                    auto dd = defs;
                    dd.armies[0].movement = 4;
                    dd.armies[0].maximum_range = 1;
                    auto g = make_grid_state(17, 9, {70});
                    g.position.grid.wrap_east_west = false;
                    place_unit(g, 0, 71, 0, 110, 0);
                    place_unit(g, 1, 75, 0, 90, 0);
                    g.position.tiles[71].unit->commander.emplace();
                    g.position.tiles[71].unit->commander->definition_id = 1;
                    const std::vector<std::uint8_t> vis(g.position.tiles.size(), 1);
                    theater_search::ReachabilityCache rc(g.position, dd, vis, 4);
                    const auto r0 = rc.route(71, 75);
                    expect(r0.turns == 2 && !r0.tiles.empty() && r0.tiles.back() == 74 &&
                               g.position.grid.distance(r0.tiles.back(), 75) == 1,
                           "ReachabilityCache::route must not let 1-turn standoff preempt 2-turn primary tile");
                }

                // (i) Wave 18: Landlocked-lake enemy navy (out of range, surrounded by dry land) excluded from dry SCSA.
                {
                    auto lg = make_grid_state(20, 12, {85});
                    lg.position.grid.wrap_east_west = false;
                    lg.position.player_sector = 0;
                    auto dd = defs;
                    dd.armies[3].maximum_range = 1;
                    place_city(lg, 0, 85, 0, 3, 0, 1);
                    place_city(lg, 1, 103, 0, 3, 1, 1);
                    place_unit(lg, 0, 86, 0, 150, 0);
                    lg.position.tiles[88].terrain_id = 1; // 1-tile inland lake, distance 3 from 85, range 1
                    place_unit(lg, 1, 88, 3, 400, 0);
                    const auto tr = evaluate_theater_joint_tree(lg.position, dd, lg.battle, 0);
                    expect(!tr.summaries.empty() && !tr.summaries[0].subfronts.empty() &&
                               tr.summaries[0].subfronts[0].enemy_strength == 0,
                           "Landlocked-lake enemy navy must not inflate dry SCSA subfront enemy_strength");
                }

                // (j) Wave 18: Landlocked-by-inactive-tiles own infantry excluded from coastal amphibious staging.
                {
                    auto sg = make_grid_state(20, 12, {107});
                    sg.position.grid.wrap_east_west = false;
                    sg.position.player_sector = 0;
                    for (auto& tile : sg.position.tiles) {
                        tile.terrain_id = 1;
                        tile.country.reset();
                    }
                    // Main island: 104 (hostile coastal city) .. 107 (own city & infantry)
                    for (int t : {104, 105, 106, 107}) sg.position.tiles[static_cast<std::size_t>(t)].terrain_id = 0;
                    place_city(sg, 0, 107, 0, 3, 0, 1);
                    place_unit(sg, 0, 107, 0, 120, 0);
                    place_city(sg, 1, 104, 0, 2, 1, 1);
                    place_unit(sg, 0, 180, 3, 120, 0); // Friendly navy in sector 0
                    // Disconnected landlocked void-walled tile 144 (distance 2 from 104) with own infantry
                    sg.position.tiles[144].terrain_id = 0;
                    for (int nb : sg.position.grid.neighbors(144)) {
                        if (nb >= 0) sg.position.tiles[static_cast<std::size_t>(nb)].active = false;
                    }
                    sg.position.countries.at(0).transport_technology = 0;
                    const auto base_tr = evaluate_theater_joint_tree(sg.position, defs, sg.battle, 0);
                    place_unit(sg, 0, 144, 0, 120, 0);
                    const auto walled_tr = evaluate_theater_joint_tree(sg.position, defs, sg.battle, 0);
                    expect(base_tr.chosen() != nullptr && walled_tr.chosen() != nullptr &&
                               base_tr.chosen()->directives.at(0).target == walled_tr.chosen()->directives.at(0).target,
                           "Void-walled own infantry must not gain coastal amphibious staging credit");
                }

                // (k) Wave 19 R1: Legal two-turn unbridged river crossing (17 -> 18 -> 19) must return ETA=2 across all 4 modes.
                {
                    auto rg = make_grid_state(12, 4, {17});
                    rg.position.grid.wrap_east_west = false;
                    for (auto& tile : rg.position.tiles) tile.active = false;
                    for (int t : {17, 18, 19}) {
                        rg.position.tiles[static_cast<std::size_t>(t)].active = true;
                        rg.position.tiles[static_cast<std::size_t>(t)].terrain_id = 0;
                    }
                    // Reciprocal unbridged river edge between 17 and 18 (dir 0 east <-> dir 3 west).
                    rg.position.tiles[17].river_edges |= static_cast<std::uint8_t>(1u << 0);
                    rg.position.tiles[18].river_edges |= static_cast<std::uint8_t>(1u << 3);
                    place_unit(rg, 0, 17, 0, 100, 0);
                    const std::vector<std::uint8_t> vis_all(rg.position.tiles.size(), 1);
                    const auto m1 = query_movement(
                        rg.position, defs, 17, {0, true, defs.armies[0].movement, vis_all, MovementVisibilityMode::fog_mask_units});
                    expect(std::find(m1.destinations.begin(), m1.destinations.end(), 18) != m1.destinations.end() &&
                               std::find(m1.destinations.begin(), m1.destinations.end(), 19) == m1.destinations.end(),
                           "1-turn river movement must reach 18 and exclude 19");
                    theater_search::ReachabilityCache rc(rg.position, defs, vis_all, 4);
                    expect(rc.route(17, 19).turns == 2 && rc.route_attack(17, 19).turns == 2 &&
                               rc.route_threat(17, 19).turns == 2 &&
                               rc.route_virtual(17, 19, 0, ArmyCategory::infantry, defs.armies[0].movement, false).turns == 2,
                           "2-turn legal unbridged river crossing must return ETA 2 across route/attack/threat/virtual");
                }

                // (l) Wave 19 R2: Unarmed [0,0] ship adjacent to a dry coastal city must contribute 0 SCSA threat.
                {
                    auto zg = make_grid_state(12, 6, {2 * 12 + 2});
                    zg.position.grid.wrap_east_west = false;
                    zg.position.player_sector = -1;
                    for (auto& tile : zg.position.tiles) tile.terrain_id = 0;
                    const int city_t = 2 * 12 + 2;
                    const int sea_t = 2 * 12 + 3; // Adjacent sea tile (distance 1)
                    zg.position.tiles[static_cast<std::size_t>(sea_t)].terrain_id = 1;
                    place_city(zg, 0, city_t, 0, 3, 0, 1);
                    place_unit(zg, 0, city_t, 0, 120, 0);
                    auto zdefs = defs;
                    zdefs.armies[3].minimum_range = 0;
                    zdefs.armies[3].maximum_range = 0;
                    place_unit(zg, 1, sea_t, 3, 150, 0);
                    const auto sc = compute_sea_components(zg.position);
                    expect(!sea_component_within_range(zg.position, sc, city_t, sc[static_cast<std::size_t>(sea_t)], 0, 0),
                           "[0,0] range must not report sea_component_within_range for adjacent dry city");
                    const auto tr = evaluate_theater_joint_tree(zg.position, zdefs, zg.battle, 0);
                    expect(!tr.summaries.empty() && !tr.summaries[0].subfronts.empty() &&
                               tr.summaries[0].subfronts[0].enemy_strength == 0,
                           "Adjacent [0,0] unarmed enemy ship must contribute 0 strength to dry coastal city SCSA subfront");
                }

                // (m) Wave 19 R3: Directed asymmetric sea_blocked_edges round-tripped through persistence must agree with movement.cpp.
                {
                    auto dg = make_grid_state(12, 6, {2 * 12 + 5});
                    dg.position.grid.wrap_east_west = false;
                    dg.position.player_sector = 0;
                    dg.content_id = "wave19-sea-dir";
                    for (auto& tile : dg.position.tiles) tile.terrain_id = 0;
                    const int s_a = 2 * 12 + 3;
                    const int s_z = 2 * 12 + 4;
                    const int city_t = 2 * 12 + 5; // Dry city adjacent to s_z (distance 2 from s_a, distance 1 from s_z)
                    dg.position.tiles[static_cast<std::size_t>(s_a)].terrain_id = 1;
                    dg.position.tiles[static_cast<std::size_t>(s_z)].terrain_id = 1;
                    // One-way channel: s_a -> s_z is ALLOWED (s_z west entry bit 3 clear), s_z -> s_a is BLOCKED (s_a east bit 0 set).
                    dg.position.tiles[static_cast<std::size_t>(s_a)].sea_blocked_edges = static_cast<std::uint8_t>(1u << 0);
                    dg.position.tiles[static_cast<std::size_t>(s_z)].sea_blocked_edges = 0;
                    place_city(dg, 0, city_t, 0, 3, 0, 1);
                    place_unit(dg, 0, city_t, 0, 120, 0);
                    auto r1defs = defs;
                    r1defs.armies[3].minimum_range = 1;
                    r1defs.armies[3].maximum_range = 1; // Range 1: must sail s_a -> s_z to threaten city_t!
                    place_unit(dg, 1, s_a, 3, 150, 0);
                    const auto saved_blob = ew4::persistence::encode_game_save(dg, 1, r1defs);
                    auto restored = ew4::persistence::decode_game_save(saved_blob, "wave19-sea-dir", r1defs);
                    restored.state.position.player_sector = -1;
                    const auto& rb = restored.state.position;
                    const auto topo = compute_sea_topology(rb);
                    expect(topo.has_asymmetric && sea_can_reach_tile(rb, topo, s_a, s_z) &&
                               !sea_can_reach_tile(rb, topo, s_z, s_a),
                           "Asymmetric directed sea topology must allow s_a -> s_z and reject s_z -> s_a");
                    expect(sea_can_reach_within_range(rb, topo, s_a, city_t, 1, 1),
                           "Warship on s_a must reach firing hex s_z along legal directed sea edge");
                    const auto tr_fwd = evaluate_theater_joint_tree(rb, r1defs, restored.state.battle, 0);
                    expect(!tr_fwd.summaries.empty() && !tr_fwd.summaries[0].subfronts.empty() &&
                               tr_fwd.summaries[0].subfronts[0].enemy_strength == 150,
                           "Warship with legal directed sea path s_a -> s_z must be counted on dry coastal subfront");
                    // Reverse the one-way mask (block s_a -> s_z, allow s_z -> s_a): warship at s_a can no longer reach s_z!
                    auto rev = restored.state;
                    rev.position.tiles[static_cast<std::size_t>(s_a)].sea_blocked_edges = 0;
                    rev.position.tiles[static_cast<std::size_t>(s_z)].sea_blocked_edges = static_cast<std::uint8_t>(1u << 3);
                    const auto rev_topo = compute_sea_topology(rev.position);
                    expect(!sea_can_reach_tile(rev.position, rev_topo, s_a, s_z) &&
                               !sea_can_reach_within_range(rev.position, rev_topo, s_a, city_t, 1, 1),
                           "Blocked directed sea edge s_a -> s_z must not reach s_z");
                    const auto tr_rev = evaluate_theater_joint_tree(rev.position, r1defs, rev.battle, 0);
                    expect(!tr_rev.summaries.empty() && !tr_rev.summaries[0].subfronts.empty() &&
                               tr_rev.summaries[0].subfronts[0].enemy_strength == 0,
                           "Warship blocked from entering s_z must not inflate dry coastal subfront enemy_strength");
                }

                // (n) Wave 20 R1: Uniform wavefront must permit next-turn transit through a friendly-occupied tile
                // that was reached with 0 remaining movement on turn 1 (19 -> 20 on T1, 20 -> 21(friend) -> 22 on T2).
                {
                    auto fg = make_grid_state(9, 5, {19});
                    fg.position.grid.wrap_east_west = false;
                    for (auto& tile : fg.position.tiles) tile.active = false;
                    for (int tid : {19, 20, 21, 22}) {
                        auto& cell = fg.position.tiles[static_cast<std::size_t>(tid)];
                        cell.active = true;
                        cell.terrain_id = 0;
                        cell.country = 0;
                        fg.position.countries.at(0).territory_order.push_back(tid);
                    }
                    auto fdefs = defs;
                    fdefs.armies[0].movement = 4;
                    const auto mover_id = place_unit(fg, 0, 19, 0, 100, 0);
                    fg.position.tiles[19].unit->movement = 4;
                    const auto friend_id = place_unit(fg, 0, 21, 0, 100, 0);
                    const std::vector<std::uint8_t> vis_all(fg.position.tiles.size(), 1);
                    theater_search::ReachabilityCache rc_friend(fg.position, fdefs, vis_all, 4);
                    expect(rc_friend.route(19, 22).turns == 2,
                           "Uniform wavefront route(19,22) with friendly unit at 21 must return ETA 2");
                    expect(rc_friend.route_attack(19, 22).turns == 2,
                           "Uniform wavefront route_attack(19,22) with friendly unit at 21 must return ETA 2");
                    expect(rc_friend.route_threat(19, 22).turns == 2,
                           "Uniform wavefront route_threat(19,22) with friendly unit at 21 must return ETA 2");
                    expect(rc_friend.route_virtual(19, 22, 0, ArmyCategory::infantry, 4, false).turns == 2,
                           "Uniform wavefront route_virtual(19,22) with friendly unit at 21 must return ETA 2");
                    BattleRandom br;
                    PlatformRandom pr;
                    const auto m1 = execute_movement(fg.position, fdefs, 0, 19, 20, fg.battle, br, pr, true);
                    expect(m1.status == MovementStatus::applied, "Turn 1 movement 19->20 must apply");
                    (void)begin_country_turn(fg.position, fdefs, 0, 2);
                    const auto m2 = execute_movement(fg.position, fdefs, 0, 20, 22, fg.battle, br, pr, true);
                    expect(m2.status == MovementStatus::applied &&
                               fg.position.tiles[22].unit && fg.position.tiles[22].unit->identity == mover_id &&
                               fg.position.tiles[21].unit && fg.position.tiles[21].unit->identity == friend_id,
                           "Turn 2 movement 20->21->22 must match planner ETA 2 while preserving friendly unit at 21");
                }

                // (o) Wave 20-21 R1 capacity: High-mobility units (movement=100 and extreme movement=1,800,000,000 on
                // 80x80) must match movement.cpp's 4000-node cap without int64 overflow across all modes & commanders.
                {
                    BattleRandom br;
                    PlatformRandom pr;
                    for (const auto& [mov_val, land_cost] :
                         std::array<std::pair<int, int>, 2>{{{100, 2}, {1'800'000'000, 1}}}) {
                        auto cdefs = defs;
                        cdefs.armies[0].movement = mov_val;
                        cdefs.terrain_movement[0] = land_cost;
                        auto lg = make_grid_state(80, 80, {3240});
                        lg.position.grid.wrap_east_west = false;
                        for (auto& tile : lg.position.tiles) tile.movement_cost = land_cost;
                        place_unit(lg, 0, 3240, 0, 100, 0);
                        lg.position.tiles[3240].unit->movement = mov_val;
                        const std::vector<std::uint8_t> vis_big(lg.position.tiles.size(), 1);
                        for (const bool with_cmd : {false, true}) {
                            if (with_cmd) {
                                lg.position.tiles[3240].unit->commander.emplace();
                                lg.position.tiles[3240].unit->commander->definition_id = 1;
                            } else {
                                lg.position.tiles[3240].unit->commander.reset();
                            }
                            theater_search::ReachabilityCache cap_cache(lg.position, cdefs, vis_big, 1);
                            const auto exec = execute_movement(lg.position, cdefs, 0, 3240, 10, lg.battle, br, pr, true);
                            expect(exec.status == MovementStatus::unreachable &&
                                       cap_cache.route(3240, 10).turns == 99 &&
                                       cap_cache.route_attack(3240, 10).turns == 99 &&
                                       cap_cache.route_threat(3240, 10).turns == 99 &&
                                       cap_cache.route_virtual(3240, 10, 0, ArmyCategory::infantry, mov_val, false).turns == 99,
                                   "ReachabilityCache must agree with execute_movement 4000-node cap for high and extreme mobility");
                        }
                    }
                }
            }
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        auto defs = make_defs();
        if (argc == 2 && std::string_view(argv[1]) == "--retarget") {
            test_retarget_approach(defs);
            test_retarget_site_prior(defs);
            test_primary_site_observations(defs);
            test_order_time_threat(defs);
            test_site_bound_signals(defs);
            test_funded_support(defs);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--surge-timing") {
            defs.ai_ablation.operator_trial = {0,1};
            test_1000_unit_performance_budget(defs);
            return 0;
        }
        auto run = [&](const char* name, auto fn) {
            try {
                fn(defs);
            } catch (const std::exception& e) {
                throw std::runtime_error(std::string(name) + ": " + e.what());
            }
        };
        run("test_remembered_contact_mutation_and_vanish_zero_leak", test_remembered_contact_mutation_and_vanish_zero_leak);
        run("test_shared_scenario_numbers", test_shared_scenario_numbers);
        if (CandidateDecision::built) run("test_guest_market_information", test_guest_market_information);
        run("test_pathfinding_corridor_blocker_zero_leak", test_pathfinding_corridor_blocker_zero_leak);
        run("test_zero_sight_tiles_production_garrison_influence_zero_leak", test_zero_sight_tiles_production_garrison_influence_zero_leak);
        run("test_dbn_negative_observation_bayes_shift", test_dbn_negative_observation_bayes_shift);
        run("test_contact_mass_conservation", test_contact_mass_conservation);
        run("test_dbn_sector_posture_inference", test_dbn_sector_posture_inference);
        run("test_ismcts_flank_ambush_hedging_and_rng_isolation", test_ismcts_flank_ambush_hedging_and_rng_isolation);
        run("test_active_recon_cavalry_bounded_scouting", test_active_recon_cavalry_bounded_scouting);
        run("test_1000_unit_performance_budget", test_1000_unit_performance_budget);
        run("test_theater_symmetry_zero_ai_cheat", test_theater_symmetry_zero_ai_cheat);
        run("test_portugal_single_port_emergency_food_purchase", test_portugal_single_port_emergency_food_purchase);
        run("test_v26_v31_save_roundtrip_and_doctrine_overrides", test_v26_v31_save_roundtrip_and_doctrine_overrides);
        run("test_reinforcement_source_and_subfront", test_reinforcement_source_and_subfront);
        run("test_shared_site_credit", test_shared_site_credit);
        run("test_response_pressure_range", test_response_pressure_range);
        run("test_empty_reaction_proofs", test_empty_reaction_proofs);
        run("test_reinforcement_debit_and_counter_budget", test_reinforcement_debit_and_counter_budget);
        run("test_restore_supply_probe_budget", test_restore_supply_probe_budget);
        run("test_leaders_after_departures", test_leaders_after_departures);
        run("test_reprice_only_the_routed_change", test_reprice_only_the_routed_change);
        run("test_empty_response_and_prior_withdrawal", test_empty_response_and_prior_withdrawal);
        run("test_restore_supply_local_strength", test_restore_supply_local_strength);
        run("test_order_time_threat", test_order_time_threat);
        run("test_forward_order_equivalence", test_forward_order_equivalence);
        run("test_funded_support", test_funded_support);
        run("test_primary_site_observations", test_primary_site_observations);
        run("test_retarget_approach", test_retarget_approach);
        run("test_retarget_site_prior", test_retarget_site_prior);
        run("test_site_bound_signals", test_site_bound_signals);
        run("test_capacity_by_membership", test_capacity_by_membership);
        run("test_friendly_reserve_accounting", test_friendly_reserve_accounting);
        run("test_wave6_hardening_invariants", test_wave6_hardening_invariants);
        std::cout << "All theater belief, SO-ISMCTS, active recon, symmetry, v26 & wave6 tests passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
