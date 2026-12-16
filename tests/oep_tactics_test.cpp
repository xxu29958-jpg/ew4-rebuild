#include "rules/ai_oep_tactics.hpp"
#include "rules/ai_oep_internal.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_execution.hpp"
#include "rules/attack_action.hpp"
#include "rules/battle_random.hpp"
#include "rules/battle_turn.hpp"
#include "rules/city_simulation.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/country_turn.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/headquarters.hpp"
#include "rules/morale.hpp"
#include "rules/movement.hpp"
#include "rules/movement_action.hpp"
#include "rules/platform_random.hpp"
#include "rules/strategy_random.hpp"
#include "rules/territory.hpp"
#include "rules/unit_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/supply_travel.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_reachability.hpp"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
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
using namespace ew4::rules;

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

void check(bool cond, const std::string& msg) {
    if (!cond) throw std::runtime_error(msg);
}

CombatDefinitions make_defs() {
    CombatDefinitions d;
    // Realistic EW4 per-die attack strengths (4..5 dice -> 40..65 HP per full-strength attack):
    // 0: line infantry (4 dice * 10 = 40 dmg, range 1, mv 4)
    // 1: elite guard infantry (5 dice * 11 = 55 dmg, range 1, mv 4, grade 1)
    // 2: light cavalry (4 dice * 11 = 44 dmg, weapon 1, range 1, mv 6)
    // 3: siege artillery (type 11, 5 dice * 13 = 65 * 1.3 vs inf = 84 open, range 1..2, mv 4, grade 1)
    // 4: escort warship (type 14, navy, 5 dice * 12 = 60 * 1.3 = 78 open, range 1..2, mv 5, grade 1)
    // 5: heavy siege artillery (type 12, 5 dice * 12 = 60 * 1.3 * 1.4 vs city = 109 raw, range 1..2, mv 4, grade 1)
    d.armies = {
        {0, ArmyCategory::infantry, 0, 10, 10, 0, 1, 1, 100, 4, 2},
        {1, ArmyCategory::infantry, 1, 11, 11, 0, 1, 1, 100, 4, 2},
        {6, ArmyCategory::cavalry, 0, 11, 11, 1, 1, 1, 100, 6, 2},
        {11, ArmyCategory::artillery, 1, 13, 13, 2, 1, 2, 100, 4, 4},
        {14, ArmyCategory::navy, 1, 12, 12, 2, 1, 2, 100, 5, 4},
        {12, ArmyCategory::artillery, 1, 12, 12, 2, 1, 2, 100, 4, 4},
    };
    auto& set = d.army_sets["fra"];
    set[{0, 0}] = {0};
    set[{1, 1}] = {1};
    set[{6, 0}] = {2};
    set[{11, 1}] = {3};
    set[{14, 1}] = {4};
    set[{12, 1}] = {5};
    d.army_sets["others"] = set;

    d.terrain_type_by_id[0] = 0; // plains
    d.terrain_type_by_id[1] = 1; // sea
    d.terrain_type_by_id[2] = 2; // forest/hills
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_penalties[1] = {0, 0, 0};
    d.terrain_penalties[2] = {15, 15, 10};
    d.terrain_penalties[3] = {20, 20, 15};
    d.terrain_movement[0] = 2;
    d.terrain_movement[1] = 1;
    d.terrain_movement[2] = 3;

    d.installation_penalties[0] = {15, 15, 25}; // trench
    d.installation_penalties[1] = {15, 15, 10}; // palisade
    d.installation_penalties[2] = {20, 20, 30}; // bunker

    d.construction_avoid[0] = {10, 16, 24, 32, 42, 48}; // city levels 1..6
    d.construction_avoid[3] = {10, 15, 22, 28, 34, 40}; // port
    d.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    d.construction_supply[3] = {10, 15, 20, 25, 30, 35};
    d.construction_income[0] = {{20, 5, 0}, {30, 8, 0}, {40, 10, 0}, {50, 15, 0}, {60, 18, 0}, {70, 20, 0}};
    d.construction_income[3] = {{15, 5, 0}, {25, 8, 0}, {35, 10, 0}};
    d.construction_maximum_level[0] = 6;
    d.construction_maximum_level[3] = 3;
    return d;
}

struct TestBoard {
    CombatSnapshot pos{};
    BattleRulesContext battle{};
    HeadquartersState hq{};
    BattleRandom battle_rng{};
    PlatformRandom platform_rng{};
    StrategyRandom strategy_rng{};
    AiSearchBounds bounds{};
};

TestBoard make_board(int w, int h, bool city_industry = false) {
    TestBoard tb;
    tb.pos.grid = {w, h, false};
    tb.pos.tiles.resize(static_cast<std::size_t>(w * h));
    for (int i = 0; i < w * h; ++i) {
        auto& t = tb.pos.tiles[static_cast<std::size_t>(i)];
        t.active = true;
        t.terrain_id = 0;
        t.movement_cost = 2;
        const int owner = (i % w < w / 2) ? 0 : 1;
        t.country = owner;
        tb.pos.countries[owner].territory_order.push_back(i);
    }
    tb.pos.countries[0].relationship_group = 1;
    tb.pos.countries[0].ai_controlled = true;
    tb.pos.countries[0].name = "fra";
    tb.pos.countries[0].army_country_name = "fra";
    tb.pos.countries[0].survival_mode = 2;
    tb.pos.countries[0].resources = {500, 300, 1000};
    tb.pos.countries[0].transport_technology = 1;

    tb.pos.countries[1].relationship_group = 2;
    tb.pos.countries[1].ai_controlled = true;
    tb.pos.countries[1].name = "aus";
    tb.pos.countries[1].army_country_name = "fra";
    tb.pos.countries[1].survival_mode = 2;
    tb.pos.countries[1].resources = {500, 300, 1000};
    tb.pos.countries[1].transport_technology = 1;

    tb.pos.city_industry = city_industry;
    tb.pos.dynamic_battlefield = true;
    tb.pos.ruleset = BattleRuleset::steady;
    if (city_industry) {
        tb.pos.geographic_sectors.assign(static_cast<std::size_t>(w * h), 0);
        tb.pos.diplomacy[make_diplomatic_key(0, 1)].status = DiplomaticStatus::war;
    }

    tb.battle.game_mode = 2;
    tb.battle.round = 4;
    tb.battle.round_limit = 30;
    tb.battle.victory_mode = 0;
    tb.bounds = {0, 0, w, h};
    return tb;
}

int idx(int w, int x, int y) { return y * w + x; }

CombatUnitSnapshot make_unit(CombatSnapshot& board, const CombatDefinitions& defs, std::size_t def_idx, int str) {
    CombatUnitSnapshot u{def_idx, str, 100, 0, 0, 0, {}};
    u.identity = allocate_unit_identity(board);
    u.command_sector = 0;
    u.movement = defs.armies.at(def_idx).movement;
    return u;
}

void set_unit_territory_order(CombatSnapshot& board, int country, const std::vector<int>& prioritized_tiles) {
    auto& order = board.countries.at(country).territory_order;
    std::vector<int> rebuilt;
    rebuilt.reserve(order.size());
    for (int t : prioritized_tiles) {
        if (std::find(order.begin(), order.end(), t) != order.end()) {
            rebuilt.push_back(t);
        }
    }
    for (int t : order) {
        if (std::find(rebuilt.begin(), rebuilt.end(), t) == rebuilt.end()) {
            rebuilt.push_back(t);
        }
    }
    order = std::move(rebuilt);
}

void apply_plan(TestBoard& tb, const CombatDefinitions& defs, int country, const AiPlan& plan) {
    if (plan.kind == AiPlanKind::attack) {
        const auto res = execute_attack(tb.pos, defs, {country, plan.source, plan.intermediate, true, false},
                                        tb.battle, tb.hq, tb.battle_rng, tb.platform_rng);
        check(res.status == AttackStatus::applied, "execute_attack failed for OEP plan");
    } else if (plan.kind == AiPlanKind::move_or_wait) {
        if (plan.source != plan.intermediate) {
            const auto res = execute_movement(tb.pos, defs, country, plan.source, plan.intermediate,
                                              tb.battle, tb.battle_rng, tb.platform_rng, true, &tb.hq);
            check(res.status == MovementStatus::applied, "execute_movement failed for OEP plan");
        } else {
            auto& u = *tb.pos.tiles[static_cast<std::size_t>(plan.source)].unit;
            u.movement = 0;
            u.attack_blocked = true;
        }
    } else if (plan.kind == AiPlanKind::move_attack) {
        const auto mv = execute_movement(tb.pos, defs, country, plan.source, plan.intermediate,
                                         tb.battle, tb.battle_rng, tb.platform_rng, true, &tb.hq);
        check(mv.status == MovementStatus::applied, "move_attack move step failed");
        const auto atk = execute_attack(tb.pos, defs, {country, plan.intermediate, plan.destination, true, false},
                                        tb.battle, tb.hq, tb.battle_rng, tb.platform_rng);
        check(atk.status == AttackStatus::applied, "move_attack attack step failed");
    }
}

// =============================================================================
// Test 1: 3-Unit Combined-Arms City Capture (Artillery Breach -> Inf Assault -> Cav Kill & Occupy)
// =============================================================================
void test_three_unit_combined_arms_city_capture(const CombatDefinitions& defs, bool committed = false) {
    auto tb = make_board(8, 5, committed);
    const int w = 8;
    const int city = idx(w, 4, 2);
    const int art_tile = idx(w, 2, 2); // range 2 from city (4,2)
    const int inf_tile = idx(w, 3, 2); // adjacent West of city
    const int cav_tile = idx(w, 3, 1); // adjacent NW of city

    change_territory_owner(tb.pos, city, 1);
    change_territory_owner(tb.pos, art_tile, 0);
    change_territory_owner(tb.pos, inf_tile, 0);
    change_territory_owner(tb.pos, cav_tile, 0);

    tb.pos.tiles[static_cast<std::size_t>(city)].construction = ConstructionSnapshot{0, 5, -1, false, 0, 200, 50, 76};
    tb.pos.tiles[static_cast<std::size_t>(city)].objective = 1;
    tb.pos.tiles[static_cast<std::size_t>(city)].unit = make_unit(tb.pos, defs, 0, 100); // sturdy garrison inside intact Lv5 city

    tb.pos.tiles[static_cast<std::size_t>(cav_tile)].unit = make_unit(tb.pos, defs, 2, 100); // cavalry
    tb.pos.tiles[static_cast<std::size_t>(inf_tile)].unit = make_unit(tb.pos, defs, 0, 100); // infantry
    tb.pos.tiles[static_cast<std::size_t>(art_tile)].unit = make_unit(tb.pos, defs, 5, 100); // heavy siege artillery

    // Deliberately put Cavalry FIRST, Infantry SECOND, Artillery LAST in territory_order!
    set_unit_territory_order(tb.pos, 0, {cav_tile, inf_tile, art_tile});
    if (committed) {
        auto& order = tb.pos.countries.at(0).theater_directives[0];
        order.sector = 0;
        order.mission = FrontMission::advance;
        order.target = city;
        order.assigned_reserves = {tb.pos.tiles[cav_tile].unit->identity, tb.pos.tiles[art_tile].unit->identity};
    }
    const auto plan_next = [&](const AiUnitRequest& request, OepClusterDiagnostics* diag = nullptr) {
        const auto order = directive_front_order(tb.pos, defs, 0, *tb.pos.tiles[request.source].unit);
        return plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, request,
                                        order ? &*order : nullptr, {}, nullptr, diag);
    };

    const auto lead = first_ai_unit(tb.pos, 0);
    check(lead.has_value() && lead->source == cav_tile, "Expected territory_order lead to be Cavalry");

    OepClusterDiagnostics diag{};
    const auto plan1 = plan_next(*lead, &diag);
    check(plan1.has_value(), "Test 1: OEP must return a combined-arms opening plan");
    check(diag.ran_oep && diag.cluster_friendly_count == 3, "Test 1: OEP must form 3-unit cluster");
    check(plan1->source == art_tile && plan1->kind == AiPlanKind::attack && plan1->intermediate == city,
          "Test 1: OEP must override territory_order and fire Siege Artillery FIRST to breach Lv5 walls (got src=" +
              std::to_string(plan1->source) + ", kind=" + std::to_string(static_cast<int>(plan1->kind)) +
              ", inter=" + std::to_string(plan1->intermediate) + ", dst=" + std::to_string(plan1->destination) +
              ", ply1=" + std::to_string(diag.best_ply1_score) + ", tot=" + std::to_string(diag.best_total_score) + ")");

    // Boundaries of the evaluation caches. Do not prescribe the winning move
    // when sharing previously known feedback or changing finalist diversity.
    for (int mode : {1, 2, 3, 4}) {
        auto cfg = defs;
        auto& trial = cfg.ai_ablation.operator_trial;
        trial.seat = 0;
        trial.oep_reuse_mode = mode;
        const auto front = directive_front_order(tb.pos, cfg, 0, *tb.pos.tiles[lead->source].unit);
        const auto run = [&](OepClusterDiagnostics& d, OepClusterConfig budget = {}) {
            return plan_oep_tactical_action(tb.pos, cfg, tb.battle, 0, tb.bounds, *lead,
                                            front ? &*front : nullptr, {}, nullptr, &d, budget);
        };
        OepClusterDiagnostics active{}, repeat{}, other{};
        auto choice = run(active);
        check(choice == run(repeat) && active == repeat && active.ran_oep &&
              active.reused_ply1 + active.reused_horizons > 0 &&
              active.total_ply1_evals + active.ply1_replays <= 64 &&
              active.total_ply2_evals <= 10 && active.total_ply3_evals <= 10,
              "Bounded deterministic reuse on a live cluster");
        if (mode == 1) {
            check(choice == plan1 && active.best_total_score == diag.best_total_score &&
                  active.best_ply2_delta == diag.best_ply2_delta && active.best_ply3_gain == diag.best_ply3_gain &&
                  active.total_ply1_evals < diag.total_ply1_evals, "Memoization preserves the live decision");
        }
        OepClusterConfig wide{};
        wide.population_size = 24;
        wide.ply2_mid_elite_count = 100;
        OepClusterDiagnostics extreme{};
        (void)run(extreme, wide);
        check(extreme.ran_oep && extreme.total_ply2_evals <= 33, "Large mid-generation requests fit storage");
        trial.seat = 1;
        check(run(other) == plan1 && other == diag, "Reuse stays on the selected seat");
    }
    // Execute the full combined-arms sequence across ticks and verify city falls same turn!
    for (int step = 0; step < 5; ++step) {
        if (tb.pos.tiles[static_cast<std::size_t>(city)].country == 0) break;
        const auto next_lead = first_ai_unit(tb.pos, 0);
        if (!next_lead) break;
        const auto p = plan_next(*next_lead);
        check(p.has_value(), "Test 1: OEP must drive subsequent combined-arms ticks");
        apply_plan(tb, defs, 0, *p);
    }
    check(tb.pos.tiles[static_cast<std::size_t>(city)].country == 0,
          "Test 1: 3-unit combined-arms OEP sequence must capture the Lv5 objective city on the same turn");
    std::cout << "[PASS] 1. test_three_unit_combined_arms_city_capture (artillery opener=" << plan1->source
              << ", evals=" << diag.total_ply1_evals << ")\n";
}

// =============================================================================
// Test 2: Pincer Envelopment Before Assault (Flanker creates opposed enemies BEFORE Main strikes!)
// =============================================================================
void test_static_blocker_detour(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    auto cfg = defs;
    change_territory_owner(b, 21, 1);
    b.tiles[20].unit = make_unit(b, cfg, 2, 100);
    b.tiles[21].unit = make_unit(b, cfg, 0, 15);
    b.tiles[22].unit = make_unit(b, cfg, 0, 100);
    b.tiles[22].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    FrontOrder order;
    order.target = 22;
    order.mission = FrontMission::advance;
    order.sector = 0;
    const auto run = [&](int budget, bool trial) {
        cfg.ai_ablation.operator_trial.seat = trial ? 0 : -1;
        cfg.ai_ablation.operator_trial.retain_static_foes = trial;
        b.tiles[20].unit->movement = budget;
        const auto vis = compute_theater_visibility(b, cfg, 0);
        const MovementOccupancy cleared{22, std::nullopt};
        const auto real = query_movement(b, cfg, 20,
            {0, true, -1, vis, MovementVisibilityMode::restrict_to_visible, {&cleared, 1}});
        const auto path = real.path_to(22);
        check((budget == 6 && path.size() == 4) || (budget == 4 && path.empty()),
              "An extra step must be necessary to avoid the visible blocker");
        auto scan = scan_board_tactically(b, cfg, 0, tb.bounds, vis, nullptr);
        auto tiers = classify_unit_tiers_with_scan(b, cfg, 0, tb.bounds, &order, vis, scan);
        OepClusterConfig limits{};
        limits.max_cluster_enemies = 1;
        ClusterContext ctx{};
        check(build_cluster_context(b, cfg, 0, tb.bounds, &order, vis, scan, tiers, 20, false, limits, ctx),
              "Build the detour cluster");
        const auto target = ctx.tile_map.find(22), blocked = ctx.tile_map.find(21);
        const auto& st = ctx.initial_state;
        check(target >= 0 && blocked >= 0 && st.tiles[target].occupant_side == 2 &&
                  st.tiles[blocked].occupant_side == (trial ? SimTile::static_foe : SimTile::bystander) &&
                  st.enemy_count == 1,
              "The only removable unit is at the destination");
        bool found = false;
        for (int i = 0; i < ctx.action_counts[0]; ++i) {
            const auto& action = ctx.actions[0][i];
            found |= action.landing_idx == target && action.requires_vacant_landing && action.via_tile_idx < 0;
        }
        if (ctx.theater_rollout) {
            bool blitz = false;
            for (int i = 0; i < ctx.blitz_counts[0]; ++i) {
                const auto& follow = ctx.blitz_options[0][i];
                blitz |= follow.kind == OepActionKind::move_only && follow.dest_idx == target;
            }
            check(blitz == !path.empty(), "A post-kill cavalry move still depends on the real detour");
        }
        return found;
    };
    check(run(6, true) && !run(4, true), "A visible legal detour requires sufficient movement after the target clears");
    if (CandidateDecision::built) {
        const CandidateDecision active(0, true);
        check(!run(6, false) && !run(4, false), "A lone unit cannot clear its own first landing");
        change_territory_owner(b, 13, 0);
        b.tiles[13].unit = make_unit(b, cfg, 3, 100);
        check(run(6, false) && !run(4, false), "An unmodeled blocker cannot grant a shortcut after a kill");
        b.tiles[13].unit->attack_blocked = true;
        check(!run(6, false), "An expended attack cannot open the landing for a peer");
    }
}

void test_vacancy_pressure(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto inspect = [&](const TestBoard& tb, const std::vector<std::uint8_t>& vis,
                       const TheaterBeliefState* belief = nullptr) {
        const auto& b = tb.pos;
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, belief);
        check(scan.own_sites.size() == 1 && scan.own_sites[0].threatened(),
              "Offshore fire must still register as pressure on the garrison");
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, 2, true, {}, ctx),
              "Expected a cluster containing the own site");
        const int site = ctx.tile_map.find(2);
        check(site >= 0, "Own site missing from the rollout");
        auto& tile = ctx.initial_state.tiles[static_cast<std::size_t>(site)];
        const auto threat = tile.initial_site_threat;
        check(threat != SiteThreat::none, "Keep pressure for relief and local defense");
        if (tile.terrain_id != 1) {
            OepGenome exit{};
            int i = 0;
            while (i < ctx.action_counts[0] && ctx.actions[0][i].kind != OepActionKind::move_only) ++i;
            check(i < ctx.action_counts[0], "Expected a way out of the city");
            exit.action_idx[0] = static_cast<std::int8_t>(i);
            LocalClusterState end{};
            const int actual = simulate_ply1_genome(ctx, exit, end).score;
            check(end.tiles[static_cast<std::size_t>(site)].occupant_side == 0, "The site was not vacated");
            tile.initial_site_threat = SiteThreat::none;
            const int open = simulate_ply1_genome(ctx, exit, end).score;
            check(threat == SiteThreat::possible_entry ? actual < open : actual == open,
                  "Only possible occupation can incur the vacancy cost");
        }
        return threat == SiteThreat::possible_entry;
    };

    auto tb = make_board(6, 2, true);
    auto& b = tb.pos;
    b.tiles[2].construction = ConstructionSnapshot{0, 4, -1, false, 0};
    b.tiles[2].unit = make_unit(b, defs, 0, 100);
    b.tiles[3].terrain_id = 1;
    b.tiles[3].unit = make_unit(b, defs, 4, 100);
    std::vector<std::uint8_t> vis(b.tiles.size(), 1);
    const CandidateDecision active(0, true);
    check(inspect(tb, vis) == !CandidateDecision::built, "A ship cannot occupy a vacated land site");
    {
        const CandidateDecision other(1, true);
        check(inspect(tb, vis), "The scope for another country must not alter this decision");
    }
    b.tiles[4].unit = make_unit(b, defs, 0, 100);
    check(inspect(tb, vis), "An earlier ship must not mask an approaching land unit");
    vis[4] = 0;
    check(inspect(tb, vis) == !CandidateDecision::built, "An unseen unit must not influence the estimate");
    b.tiles[4].unit.reset();
    check(inspect(tb, vis) == !CandidateDecision::built, "Hidden occupancy must be interchangeable");
    TheaterBeliefState belief{};
    auto& contact = belief.tile_beliefs[4];
    contact.expected_strength = 50;
    contact.dominant_owner = 1;
    contact.presence_prob_permille = 449;
    check(inspect(tb, vis, &belief) == !CandidateDecision::built, "Weak contacts retain the original threshold");
    contact.presence_prob_permille = 450;
    check(inspect(tb, vis, &belief), "A credible contact still matters alongside offshore fire");
    vis[4] = 1;
    b.tiles[3].unit = make_unit(b, defs, 0, 100);
    b.tiles[3].unit->transported = true;
    check(inspect(tb, vis), "Troops at sea can land");
    b.tiles[3].unit = make_unit(b, defs, 4, 100);
    b.tiles[2].terrain_id = 1;
    b.tiles[2].construction = ConstructionSnapshot{3, 3, -1, false, 0};
    b.tiles[2].unit = make_unit(b, defs, 4, 100);
    check(inspect(tb, vis), "A port in navigable water remains vulnerable to ships");
}

void test_shared_retreat_landing(const CombatDefinitions& defs) {
    using namespace oep_detail;
    const CandidateDecision active(0, true);
    auto tb = make_board(4, 1, true);
    auto& b = tb.pos;
    b.tiles[1].unit = make_unit(b, defs, 0, 34);
    b.tiles[2].unit = make_unit(b, defs, 0, 100);
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
    FrontOrder order;
    order.target = 0;
    order.sector = 0;
    order.mission = FrontMission::defend;
    for (bool directed : {false, true}) {
        const FrontOrder* front = directed ? &order : nullptr;
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, front, vis, scan);
        OepClusterConfig limits{};
        if (directed) limits.max_pivotal_actions = 2;
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, front, vis, scan, tiers, 1, true, limits, ctx) &&
              ctx.legal_vacant_world_landings[0] == std::vector<int>{0}, "Expected one free exit");
        const auto exit = ctx.tile_map.find(0);
        int slot = -1;
        for (int i = 0; i < ctx.action_counts[0]; ++i) {
            const auto& a = ctx.actions[0][i];
            if (a.kind != OepActionKind::move_only || a.landing_idx != exit) continue;
            check(slot < 0, "One move must occupy only one slot");
            slot = i;
        }
        check(slot > 0 && (!directed || (ctx.action_counts[0] == 2 && ctx.actions[0][slot].is_objective_capture)),
              "Retain the order endpoint even at capacity");
        check(ctx.actions[0][slot].is_retreat, "Deduplication lost the retreat role on a shared landing");
        SplitMix64 rng{};
        const auto preservation = make_doctrinal_genome(ctx, 3, rng);
        check(preservation.action_idx[0] == slot, "The preservation seed cannot find the available exit");
    }
}

void test_rollout_movement_order(const CombatDefinitions& defs) {
    using namespace oep_detail;
    const CandidateDecision active(0, true);
    auto cfg = defs;
    cfg.armies[0].movement = 6;
    const auto compare = [&](bool early, int bridge, int budget) {
        // 0 discovers 1 then 3. Only one of the two river crossings can
        // improve through the other neighbor before its node is processed.
        auto tb = make_board(3, 3, true);
        auto& b = tb.pos;
        const int across = early ? 1 : 3;
        const int beyond = early ? 2 : 6;
        for (int i = 0; i < 9; ++i)
            b.tiles[i].active = i == 0 || i == 1 || i == 3 || i == beyond;
        b.tiles[0].unit = make_unit(b, cfg, 0, 100);
        b.tiles[0].unit->movement = budget;
        b.tiles[0].river_edges = early ? 1 : 2;
        auto& bank = b.tiles[across];
        bank.river_edges = early ? 8 : 16;
        if (bridge >= 0) bank.bridge_edges[bridge] = bank.river_edges;
        const auto vis = compute_theater_visibility(b, cfg, 0);
        const auto live = query_movement(b, cfg, 0, {0, true, -1, vis});
        check(!live.path_to(across).empty() && live.path_to(beyond).empty() ==
              (budget < 6 || (early && bridge < 0)), "Unexpected reference route over the river");
        if (budget == cfg.armies[0].movement) {
            theater_search::ReachabilityCache routes(b, cfg, vis, 2);
            check(routes.route(0, beyond).turns == (live.path_to(beyond).empty() ? 2 : 1),
                  "Theater arrival time disagrees with the first legal march");
        }
        const auto scan = scan_board_tactically(b, cfg, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, cfg, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, cfg, 0, tb.bounds, nullptr, vis, scan, tiers, 0, true, {}, ctx) &&
              ctx.tile_map.find(beyond) >= 0, "Both banks and the far approach must be in the cluster");
        const auto& st = ctx.initial_state;
        std::array<std::int8_t, kMaxClusterTiles> out{};
        const int count = sim_reachable_vacant_tiles(ctx, st, st.friendlies[0], 1, out);
        check(static_cast<int>(live.destinations.size()) == count &&
              std::all_of(out.begin(), out.begin() + count, [&](int i) {
                  return !live.path_to(st.tiles[i].world_tile).empty();
              }), "Rollout and command disagree about reachability across the river");
    };
    compare(false, -1, 6); // Tentative node can still improve.
    for (int bank = 0; bank < 3; ++bank) compare(true, bank, 6);
    compare(true, 0, 1);   // An expensive first step is still a legal destination.
    compare(true, -1, 6);  // A processed crossing cannot be reopened.
}

void test_single_unit_budget(const CombatDefinitions& defs) {
    using namespace oep_detail;
    const CandidateDecision active(0, true);
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    b.tiles[21].unit = make_unit(b, defs, 0, 34);
    b.tiles[22].unit = make_unit(b, defs, 0, 90);
    FrontOrder order;
    order.target = 22;
    order.sector = 0;
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
    const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, &order, vis, scan);
    const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
    for (int cap : {2, 3, 12}) {
        OepClusterConfig limits{};
        limits.max_pivotal_actions = cap;
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, &order, vis, scan, tiers, 21, false, limits, ctx) &&
              ctx.initial_state.friendly_count == 1 && ctx.blitz_counts[0] == 1 &&
              ctx.action_counts[0] == cap, "Expected a full single-unit portfolio with no follow-up");
        OepClusterDiagnostics stats;
        auto plan = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, lead, &order, vis, nullptr, &stats, limits);
        check(plan && stats.ran_oep && stats.total_ply1_evals == cap,
              "Every single-unit action fits in the initial population and needs one first pass");
        check(stats.total_ply2_evals <= std::min(cap, 10) && stats.total_ply3_evals <= std::min(cap, 10),
              "Single-unit replies must stay inside the original horizon budget");
        bool represented = false;
        for (int i = 0; i < cap; ++i) {
            const auto& action = ctx.actions[0][i];
            const auto live = action_to_live_plan(ctx, b, defs, 0, vis, 0, action);
            check(live.has_value(), "A lone primary option must be executable");
            represented |= *live == *plan;
        }
        check(represented, "The plan must use the same command conversion as its portfolio");
        if (cap == 12) {
            // Only six first-pass slots plus the explicit defensive finalists.
            limits.population_size = 4;
            limits.generations = 1;
            const auto small = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, lead, &order, vis,
                                                        nullptr, &stats, limits);
            check(small && stats.ran_oep && stats.total_ply1_evals <= 9,
                  "A small population must not pay for all twelve options");
        }
    }
}

void test_oep_distinct_replies(const CombatDefinitions& defs) {
    // Four visible actors. Two idle permutations tie up the mid-round
    // comparison. There is a better sampled response outside the last pool.
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    b.tiles[22].unit = make_unit(b, defs, 0, 64);
    b.tiles[14].unit = make_unit(b, defs, 2, 88);
    b.tiles[21].unit = make_unit(b, defs, 0, 60);
    b.tiles[12].unit = make_unit(b, defs, 0, 80);
    FrontOrder order;
    order.target = 22;
    order.sector = 0;
    const auto visible = compute_theater_visibility(b, defs, 0);
    const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
    const auto before = b;
    const CandidateDecision enabled(0, true);
    const auto run = [&](int seat, int mode, OepClusterConfig limits = {}) {
        auto cfg = defs;
        cfg.ai_ablation.operator_trial.seat = seat;
        if (mode >= 0) cfg.ai_ablation.operator_trial.oep_reuse_mode = mode;
        OepClusterDiagnostics d{};
        const auto plan = plan_oep_tactical_action(b, cfg, tb.battle, 0, tb.bounds, lead, &order,
                                                   visible, nullptr, &d, limits);
        check(plan && d.ran_oep && d.cluster_friendly_count == 2 && d.cluster_enemy_count == 2,
              "Distinct replies need the original two-on-two decision");
        return std::pair{*plan, d};
    };
    const auto original = run(0, 0);
    const auto automatic = run(-1, -1);
    check(automatic == run(1, 0) && automatic == run(0, -1) && automatic == run(-1, -1),
          "A different seat or an unrelated trial changed reply accounting");
    const auto& prior = original.second;
    const auto& after = automatic.second;
    check(prior.reused_horizons == 0 && prior.reused_ply1 == 0 && prior.seed_hash == after.seed_hash,
          "Explicit zero must keep the original sample and disable score reuse");
    if (CandidateDecision::built) {
        const auto cached = run(0, 1);
        const auto finalists = run(0, 3);
        check(cached.first == original.first && cached.second.selected_rank == prior.selected_rank,
              "Caching a reply alone must preserve the decision");
        check(after.reused_ply1 > 0 && after.reused_horizons > 0 &&
              after.selected_rank > finalists.second.selected_rank && after.selected_rank > prior.selected_rank,
              "A distinct middle-round alternative lost its saved comparison");
        check(after.ply1_replays <= prior.ply1_replays &&
              after.total_ply1_evals + after.ply1_replays < prior.total_ply1_evals + prior.ply1_replays,
              "Refilling a duplicate spent another comparison");
        OepClusterConfig limits{};
        limits.population_size = 24;
        limits.ply2_mid_elite_count = 100;
        const auto wide = run(-1, -1, limits).second;
        check(wide.ply1_replays <= 32 && wide.ply1_replays <= run(0, 0, limits).second.ply1_replays,
              "A large middle round outgrew its original horizon budget");
    } else {
        check(original == automatic, "The ordinary build enabled tactical reuse");
    }
    check(before == b, "Scoring a deferred alternative mutated the live position");
    apply_plan(tb, defs, 0, automatic.first);
}

void test_oep_shared_refill_budget(const CombatDefinitions& defs) {
    // Two equivalent middle-round actions survive as different finalists.
    // Replacing the repeated finalist already used the saved comparison.
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    b.tiles[22].unit = make_unit(b, defs, 0, 57);
    b.tiles[14].unit = make_unit(b, defs, 2, 88);
    b.tiles[21].unit = make_unit(b, defs, 0, 60);
    b.tiles[12].unit = make_unit(b, defs, 0, 80);
    b.tiles[20].unit = make_unit(b, defs, 3, 60);
    b.tiles[30].unit = make_unit(b, defs, 2, 65);
    FrontOrder order;
    order.target = 22;
    order.sector = 0;
    const auto visible = compute_theater_visibility(b, defs, 0);
    const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
    const CandidateDecision enabled(0, true);
    auto legacy = defs;
    legacy.ai_ablation.operator_trial.seat = 0;
    legacy.ai_ablation.operator_trial.oep_reuse_mode = 0;
    OepClusterDiagnostics prior{}, now{};
    const auto a = plan_oep_tactical_action(b, legacy, tb.battle, 0, tb.bounds, lead, &order,
                                            visible, nullptr, &prior);
    const auto c = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, lead, &order,
                                            visible, nullptr, &now);
    check(a && a == c && now.ran_oep && now.cluster_friendly_count == 4 &&
          now.selected_rank == prior.selected_rank && now.reused_horizons > 0,
          "The overlapping refill fixture must keep its original winner");
    check(prior.ply1_replays == 4 && now.ply1_replays == prior.ply1_replays,
          "A middle and a final replacement spent the same saved comparison twice");
}

void test_parent_feedback(const CombatDefinitions& defs) {
    // Identical entries in the population used two different scores after
    // one had already been evaluated against a reply. The shallow copy
    // excluded a different parent. Keep the original action and search caps.
    const CandidateDecision active(0, true);
    auto tb = make_board(9, 5, true);
    tb.battle.round = 1;
    auto& b = tb.pos;
    b.tiles[22].unit = make_unit(b, defs, 0, 57);
    b.tiles[14].unit = make_unit(b, defs, 2, 88);
    b.tiles[21].unit = make_unit(b, defs, 0, 60);
    b.tiles[12].unit = make_unit(b, defs, 0, 80);
    FrontOrder order;
    order.target = 22;
    order.sector = 0;
    const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto before = b;
    OepClusterDiagnostics d{};
    const auto plan = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, lead, &order,
                                               vis, nullptr, &d);
    check(plan && d.ran_oep && d.cluster_friendly_count == 2 && d.cluster_enemy_count == 2 && b == before,
          "Expected the unmodified two-on-two parent comparison");
    check(d.best_ply1_score == 156 && d.best_ply2_delta == -84 && d.selected_rank == 85,
          "A shallow copy bypassed the known reply in the breeding pool");
    check(d.total_ply1_evals + d.ply1_replays <= 64 && d.ply1_replays <= 9 &&
          d.total_ply2_evals <= 10 && d.total_ply3_evals <= 10,
          "Parent selection exceeded the configured proposal or reply budget");
    apply_plan(tb, defs, 0, *plan);
}

void test_blocked_openers() {
    using namespace ew4::rules::oep_detail;
    ClusterContext ctx{};
    auto& initial = ctx.initial_state;
    initial.friendly_count = 4;
    initial.tile_count = 8;
    for (int u = 0; u < 4; ++u) {
        initial.friendlies[u].alive = true;
        initial.friendlies[u].tile_idx = static_cast<std::int8_t>(u);
        initial.friendlies[u].start_tile_idx = static_cast<std::int8_t>(u);
        initial.tiles[u].occupant_side = 1;
        initial.tiles[u].occupant_slot = static_cast<std::int8_t>(u);
        ctx.action_counts[u] = 2;
        ctx.actions[u][1].kind = OepActionKind::move_only;
        ctx.actions[u][1].landing_idx = static_cast<std::int8_t>(u + 1);
        ctx.actions[u][1].requires_vacant_landing = u < 3;
    }
    // Two alternative openers target occupied tiles. The same other unit
    // can still go. Neither failed opener moves or triggers a strike.
    ctx.actions[1][1].kind = OepActionKind::move_attack;
    ctx.actions[1][1].target_idx = 5;
    initial.tiles[5].occupant_side = 2;
    OepGenome a{};
    a.order = {0, 1, 2, 3};
    a.action_idx = {1, 0, 0, 1};
    auto b = a;
    b.action_idx = {0, 1, 0, 1};
    auto idle = a;
    idle.action_idx[0] = 0;
    auto twice = b;
    twice.action_idx[0] = 1;
    const auto key = [&](const OepGenome& g) { return evaluation_key(ctx, g, OepIdentity::reply); };
    check(key(a) == key(b), "Two equally blocked openers spent separate reply slots");
    check(key(idle) != key(a) && key(a) != key(twice),
          "A failed move and a voluntary wait have different costs");
    check(evaluation_key(ctx, a, OepIdentity::active_orders) != evaluation_key(ctx, b, OepIdentity::active_orders),
          "Retain the original orders for explicit ablation and accounting");
    auto c = b;
    c.action_idx[1] = 0;
    c.action_idx[2] = 1;
    check(key(a) == key(c), "The common suffix must not move before a blocked opener");
    c.order = {3, 2, 0, 1}; // The first live move can now vacate the landing.
    check(key(a) != key(c) && key(idle) != key(c) &&
          key(c) == evaluation_key(ctx, c, OepIdentity::active_orders),
          "Do not discard a conditional follow-up that could now succeed");
    LocalClusterState state{};
    const auto single = simulate_ply1_genome(ctx, a, state);
    const auto strike = simulate_ply1_genome(ctx, b, state);
    const auto doubled = simulate_ply1_genome(ctx, twice, state);
    const auto wait = simulate_ply1_genome(ctx, idle, state);
    const auto exchange = simulate_ply1_genome(ctx, c, state);
    check(single.score == strike.score && single.score == wait.score - 6 && doubled.score == wait.score - 12 &&
          exchange.illegal_wait_degrades == 0 && state.friendlies[2].tile_idx == 3 && state.friendlies[3].tile_idx == 4,
          "Only the initial blocked moves incur penalties, subsequent exchanges remain executable");
    initial.tiles[2].occupant_side = 0;
    check(key(a) != key(b), "A visible vacancy must restore the move and strike");
    ctx.actions[1][1].landing_idx = 5;
    check(key(a) == key(b), "An occupied enemy landing blocks a first move too");
    ctx.actions[1][1].surge_entry = true;
    check(key(a) != key(b), "Keep a contingent surge entry distinct");
    ctx.actions[1][1].surge_entry = false;
    OepEvaluationCache scores{};
    const auto order = [&](const OepGenome& g) { return evaluation_key(ctx, g, OepIdentity::simulation); };
    a.rank_key = -37;
    a.has_ply2 = true;
    scores.remember(order(a), a);
    const auto original = b.action_idx;
    check(!scores.lookup(order(b)) && scores.restore_blocked_reply(ctx, b) && b.rank_key == -37 &&
          b.action_idx == original && !scores.restore_blocked_reply(ctx, idle) &&
          !scores.restore_blocked_reply(ctx, twice) && !scores.restore_blocked_reply(ctx, c),
          "Borrow only the requested reply without rebinding orders or changing parent feedback");
    scores.remember(order(b), b);
    scores.remember(order(c), c);
    check(scores.count == 3 && scores.lookup(order(a)) && scores.lookup(order(b)),
          "Account for both requests until ordinary admissions finish");
    scores.fold_blocked_replies(ctx);
    check(scores.count == 2 && scores.lookup(key(a)) && scores.lookup(key(b)) && scores.lookup(key(c)),
          "Each duplicate must free only one slot and preserve every prior outcome");
    scores.remember(key(idle), idle);
    check(scores.count == 3 && scores.lookup(key(idle)), "The released slot can compare an alternative");
}

void test_parent_coverage() {
    using namespace ew4::rules::oep_detail;
    ClusterContext ctx{};
    ctx.initial_state.friendly_count = 3;
    const auto id = OepIdentity::simulation;
    // The winning wait is legal. Three idle permutations of it also rise
    // when its shallow copies inherit the reply. Keep the other choices.
    std::array<OepGenome, 9> pop{};
    for (int i = 0; i < 9; ++i) {
        auto& g = pop[i];
        g.order = {0, 1, 2};
        g.signature = i;
        g.rank_key = g.ply1_score = 40 - i;
        if (i > 0 && i < 6) {
            g.action_idx[0] = static_cast<std::int8_t>(i);
            ctx.actions[0][i].kind = OepActionKind::move_only;
        } else {
            g.ply1_score = 20;
            g.rank_key = i == 0 ? 41 : 20;
            g.has_ply2 = i == 0;
            if (i == 6) g.order = {1, 0, 2};
            if (i == 7) g.order = {2, 1, 0};
            if (i == 8) g.order = {0, 2, 1};
        }
    }
    pop[0].signature = 42; // Even a lower signature must not evict the paid wait.
    OepEvaluationCache cache{};
    cache.remember(evaluation_key(ctx, pop[0], id), pop[0]);
    std::array<OepParent, 9> parents{};
    rank_oep_parents(ctx, pop, &cache, id, parents, 4, 6);
    for (int i = 0; i < 6; ++i)
        check(parents[i].genome == &pop[i], "A better score for a copy crowded out a distinct parent");
    for (int i = 6; i < 9; ++i)
        check(parents[i].rank == 41 && parents[i].genome == &pop[i],
              "An idle permutation lost its feedback or its original genes");

    // A genuinely stronger option can still enter. A duplicated proposal
    // already near the top leaves room for another copy, even after repair.
    auto changed = pop;
    changed[0] = pop[1];
    changed[0].blitz_idx[0] = 1; // Same move with an inactive continuation.
    changed[0].signature = 0;
    rank_oep_parents(ctx, changed, &cache, id, parents, 4, 6);
    check(parents[0].genome == &changed[6] && parents[1].genome == &changed[7] &&
          parents[2].genome == &changed[0] && parents[3].genome == &changed[2] &&
          parents[4].genome == &changed[3] && parents[5].genome == &changed[4],
          "Do not reserve a seat for a particular action or discard all copies");
}

void test_parent_ranking_is_local() {
    using namespace ew4::rules::oep_detail;
    ClusterContext ctx{};
    ctx.initial_state.friendly_count = 3;
    ctx.actions[0][1].kind = OepActionKind::move_only;
    ctx.actions[1][1].kind = OepActionKind::attack_only;
    ctx.actions[1][1].target_idx = 3;
    ctx.blitz_options[1][1] = {OepActionKind::attack_only, 4, 1};
    OepGenome paid{};
    paid.order = {0, 1, 2};
    paid.action_idx = {1, 1, 0};
    paid.ply1_score = -18;
    paid.rank_key = -968;
    paid.has_ply2 = true;
    paid.signature = 44;
    auto copy = paid;
    copy.has_ply2 = false;
    copy.rank_key = -18;
    auto same = copy;
    same.order = {2, 0, 1};
    same.blitz_idx[0] = 1; // No follow-up on a pure move.
    same.signature = 45;
    auto other = copy;
    other.blitz_idx[1] = 1; // A second strike on a different target can matter.
    other.signature = 46;
    other.ply1_score = -36;
    other.rank_key = -36;
    auto reversed = copy;
    reversed.order = {1, 0, 2};
    reversed.signature = 47;
    reversed.ply1_score = -50;
    reversed.rank_key = -50;

    const std::array pop{copy, same, other, reversed, paid};
    std::array<OepParent, pop.size()> parents{};
    OepEvaluationCache cache{};
    const auto id = OepIdentity::simulation;
    cache.remember(evaluation_key(ctx, paid, id), paid);
    rank_oep_parents(ctx, pop, &cache, id, parents, 2, 4);
    check(parents[0].genome == &pop[2] && parents[1].genome == &pop[3] &&
          parents[2].rank == -968 && parents[3].rank == -968 && parents[4].rank == -968,
          "Copies must share the response without affecting distinct orders or a possible second strike");
    check(pop[0].rank_key == -18 && !pop[0].has_ply2 && pop[4].has_ply2 && cache.count == 1,
          "Parent selection must not mark any new evaluation as paid");
    check(parents[4].genome == &pop[1] && parents[4].genome->blitz_idx[0] == 1,
          "Breeding must keep the actual genes and signature tie break");

    // A good reply is just as binding as a bad one. Replace only the test cache.
    auto good = paid;
    good.rank_key = 32;
    OepEvaluationCache fresh{};
    fresh.remember(evaluation_key(ctx, good, id), good);
    const auto unscored = std::span(pop).first(4);
    rank_oep_parents(ctx, unscored, &fresh, id, parents, 2, 3);
    check(parents[0].rank == 32 && parents[1].rank == 32 && parents[2].rank == -36,
          "A new decision should use its own favorable feedback");
    rank_oep_parents(ctx, pop, nullptr, id, parents, 2, 4);
    check(parents[0].genome == &pop[0] && parents[0].rank == -18 && parents[4].rank == -968,
          "Without decision reuse the original pool order must survive");
}

void test_movement_without_a_strike(const CombatDefinitions& defs) {
    const CandidateDecision active(0, true);
    auto run = [&](bool support, int defender, int round) {
        auto tb = make_board(9, 5, true);
        tb.battle.round = round;
        auto& b = tb.pos;
        if (support) b.tiles[22].construction = ConstructionSnapshot{0, 2, -1, false, 0, 125, 30, 45};
        b.tiles[22].unit = make_unit(b, defs, 0, defender);
        b.tiles[14].unit = make_unit(b, defs, 2, 88);
        b.tiles[21].unit = make_unit(b, defs, 2, 20);
        if (support) b.tiles[12].unit = make_unit(b, defs, 0, 80);
        FrontOrder order;
        order.target = 22;
        order.sector = 0;
        const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
        const auto vis = compute_theater_visibility(b, defs, 0);
        const auto before = b;
        OepClusterDiagnostics d{};
        const auto plan = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, lead, &order, vis, nullptr, &d);
        check(plan && d.ran_oep && d.cluster_friendly_count == 1 + int(support) &&
              d.cluster_enemy_count == 2 && b == before, "Expected an isolated cavalry decision");
        apply_plan(tb, defs, 0, *plan);
        return d;
    };
    // One redundant move can make room for a new reply. If that same
    // move occurs in both rounds, the saving may still be spent only once.
    const auto open = run(false, 50, 2);
    const auto shared = run(true, 100, 2);
    const auto unused = run(true, 10, 4);
    check(open.ply1_replays == 4 && open.selected_rank == -33,
          "A move was deepened twice solely because of an unused cavalry follow-up");
    // The greedy plan still scores -46. Using known replies during breeding
    // finds the stationary attack after the same opener, within six replays.
    check(shared.ply1_replays == 6 && shared.baseline_score == -46 && shared.chosen_lead_tile == 12 &&
          shared.best_ply1_score == 49 && shared.best_ply2_delta == -104 && shared.selected_rank == -39,
          "The shared inactive follow-up budget or the two-unit comparison regressed");
    check(unused.ply1_replays <= 7 && unused.selected_rank > 356,
          "An unused middle-round comparison should still reach the eligible alternative");
}

void test_oep_evaluation_identity() {
    using namespace ew4::rules::oep_detail;
    ClusterContext ctx{};
    ctx.initial_state.friendly_count = 4;
    for (int i = 0; i < 4; ++i) {
        ctx.actions[i][0].kind = OepActionKind::wait;
        ctx.actions[i][1].kind = OepActionKind::move_only;
        ctx.actions[i][2].kind = OepActionKind::attack_only;
        ctx.action_counts[i] = 3;
    }
    OepGenome a{};
    a.order = {0, 1, 2, 3};
    a.action_idx = {1, 0, 2, 0};
    a.signature = compute_genome_signature(a, 4);
    auto b = a;
    b.order = {3, 0, 2, 1};
    b.blitz_idx[1] = 1;
    b.signature = compute_genome_signature(b, 4);
    check(evaluation_key(ctx, a, OepIdentity::genome) != evaluation_key(ctx, b, OepIdentity::genome) &&
          evaluation_key(ctx, a, OepIdentity::active_orders) == evaluation_key(ctx, b, OepIdentity::active_orders),
          "Idle ordering is inert for execution but distinct for mutation");
    for (int i = 0; i < 3; ++i) {
        auto other = b;
        if (i == 0) std::swap(other.order[1], other.order[2]);
        if (i == 1) other.action_idx[0] = 2;
        if (i == 2) other.blitz_idx[2] = 1;
        check(evaluation_key(ctx, other, OepIdentity::active_orders) != evaluation_key(ctx, a, OepIdentity::active_orders),
              "Preserve active order, selected action and blitz");
    }
    auto march = a;
    march.blitz_idx[0] = 1;
    check(evaluation_key(ctx, a, OepIdentity::active_orders) != evaluation_key(ctx, march, OepIdentity::active_orders) &&
          evaluation_key(ctx, a, OepIdentity::genome) != evaluation_key(ctx, march, OepIdentity::genome) &&
          evaluation_key(ctx, a, OepIdentity::simulation) == evaluation_key(ctx, march, OepIdentity::simulation),
          "Only a simulation may ignore a pure move's follow-up");
    auto& order = ctx.actions[0][1];
    ctx.initial_state.friendlies[0].tile_idx = 1;
    order.target_idx = 3;
    order.landing_idx = 2;
    ctx.blitz_counts[0] = 2;
    const auto separate = [&]() {
        return evaluation_key(ctx, a, OepIdentity::simulation) != evaluation_key(ctx, march, OepIdentity::simulation);
    };
    for (const auto kind : {OepActionKind::attack_only, OepActionKind::move_attack}) {
        order.kind = kind;
        ctx.blitz_options[0][1] = {OepActionKind::attack_only, 4, 1};
        check(separate(), "An attack may still strike a different defender");
        ctx.blitz_options[0][1] = {OepActionKind::attack_only, 3, 0};
        check(!separate(), "A blitz cannot hit the defender whose defeat enabled it");
        ctx.blitz_options[0][1] = {OepActionKind::move_only, 3, -1};
        check(separate() == (kind == OepActionKind::attack_only),
              "Only a stationary strike can preserve a move into the vacated site");
    }
    order.landing_idx = 1;
    check(separate(), "A zero-length move must not be assumed to consume movement");
    order.kind = OepActionKind::move_only;
    // A score found through the second address must still be copied into
    // the original slot. Overwriting the hinted entry cannot create a hit.
    OepEvaluationCache indexed{};
    const auto first = evaluation_key(ctx, a, OepIdentity::active_orders);
    const auto alternate = evaluation_key(ctx, march, OepIdentity::active_orders);
    const auto identity = evaluation_key(ctx, a, OepIdentity::simulation);
    auto& original = indexed.shallow_slot(identity, &first);
    original = {identity, a};
    original.result.ply1_score = -19;
    auto& copy = indexed.shallow_slot(identity, &alternate);
    check(&original != &copy && copy.result.ply1_score == -19,
          "Equivalent moves in different slots must share only their simulated score");
    copy = {alternate, march};
    copy.result.ply1_score = 8;
    original = {alternate, march};
    original.result.ply1_score = 7;
    check(indexed.shallow_slot(identity, &first).key != identity,
          "A stale hint produced a false hit");

    auto inverse = a;
    std::swap(inverse.order[0], inverse.order[2]);
    a.signature = 50;
    inverse.signature = 30;
    b.signature = 10;
    std::array<OepGenome, 8> admitted{a, inverse, b};
    check(refill_oep_finalists(ctx, admitted, 3, 3, {}, OepIdentity::simulation).kept == 2 && admitted[0].signature == 10,
          "Preserve the original tie winner even if a shallow copy was ranked later");
    auto extra = a;
    extra.action_idx[0] = 2;
    extra.signature = 1;
    const std::array candidates{a, b, extra};
    admitted = {a, b, inverse};
    check(refill_oep_finalists(ctx, admitted, 3, 2, candidates, OepIdentity::simulation).kept == 3 &&
          admitted[1].signature == 30 && admitted[2].signature == 1,
          "Keep the protected entry and fill one released ordinary slot");
    admitted = {a, inverse, b};
    check(refill_oep_finalists(ctx, admitted, 3, 2, candidates, OepIdentity::simulation).kept == 2,
          "A redundant protection slot is not a new ordinary search slot");
    OepEvaluationCache cache{};
    a.ply1_score = 0;
    a.ply2_delta = -24;
    a.total_score = -20;
    a.rank_key = -42;
    a.potential_delta = -2;
    a.has_ply2 = true;
    auto duplicate = a;
    duplicate.rank_key = 0;
    duplicate.has_ply2 = false;
    cache.remember(evaluation_key(ctx, a, OepIdentity::genome), a);
    check(cache.restore(evaluation_key(ctx, duplicate, OepIdentity::genome), duplicate) &&
          duplicate.rank_key == -42 && duplicate.has_ply2 && duplicate.potential_delta == -2,
          "A shallow copy cannot evade a completed negative evaluation");
    check(!cache.restore(evaluation_key(ctx, b, OepIdentity::genome), b), "No cross-genotype deep feedback");
    OepEvaluationCache flat{};
    a.has_ply2 = false;
    a.ply2_delta = a.total_score = a.ply1_score = 0;
    a.rank_key = 0;
    a.potential_delta = 0;
    flat.remember(evaluation_key(ctx, a, OepIdentity::active_orders), a);
    const auto before = b;
    check(flat.restore(evaluation_key(ctx, b, OepIdentity::active_orders), b) && !b.has_ply2 && !b.has_ply3 &&
          b.rank_key == 0 && b.order == before.order && b.blitz_idx == before.blitz_idx &&
          b.signature == before.signature, "A horizon with no reply is complete and preserves genes");
}

void test_counterattack_skill_direction(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto cfg = defs;
    cfg.armies.at(0).maximum_attack = 20;
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    change_territory_owner(b, 21, 1);
    change_territory_owner(b, 22, 0);
    b.tiles[21].unit = make_unit(b, cfg, 0, 100);
    b.tiles[22].unit = make_unit(b, cfg, 0, 100);
    const auto vis = compute_theater_visibility(b, cfg, 0);
    const auto scan = scan_board_tactically(b, cfg, 0, tb.bounds, vis, nullptr);
    const auto tiers = classify_unit_tiers_with_scan(b, cfg, 0, tb.bounds, nullptr, vis, scan);
    ClusterContext ctx{};
    check(build_cluster_context(b, cfg, 0, tb.bounds, nullptr, vis, scan, tiers, 22, false, {}, ctx),
          "Build adjacent exchange");
    const auto& st = ctx.initial_state;
    const auto& us = st.friendlies[0];
    const auto& them = st.enemies[0];
    const auto actual = resolve_damage_exchange(b, cfg, 22, 21);
    check(actual.counterattack_eligible &&
          sim_counterattack_eligible(ctx, st, us.tile_idx, them.tile_idx, us, them), "Both sides can exchange");
    for (int seed = 1; seed <= 64; ++seed) {
        BattleRandom rng(seed);
        const auto ref = calculate_damage(actual, rng);
        for (int skill : {31, 32}) {
            auto changed = actual;
            changed.defender.has_skill_31 = skill == 31;
            changed.attacker.has_skill_32 = skill == 32;
            BattleRandom same(seed);
            const auto paid = calculate_damage(changed, same);
            check(paid.damage_to_attacker == ref.damage_to_attacker &&
                      paid.damage_to_defender == ref.damage_to_defender &&
                      paid.attack_rolls.values == ref.attack_rolls.values &&
                      paid.counterattack_rolls.values == ref.counterattack_rolls.values &&
                      same.state() == rng.state(), "Only the original attacker can trigger 31 and defender 32");
        }
    }
    const auto predict = [&](bool counter, int skill) {
        auto src = counter ? them : us;
        auto dst = counter ? us : them;
        src.has_skill_31 = skill == 31;
        dst.has_skill_32 = skill == 32;
        return sim_expected_one_way_damage(ctx, st, src.tile_idx, dst.tile_idx, src, dst,
                                           counter ? 2 : 1, counter ? 1 : 2, counter);
    };
    auto& trial = cfg.ai_ablation.operator_trial;
    const auto reference = predict(true, 0);
    if (CandidateDecision::built) {
        for (int country : {0, 1}) {
            const CandidateDecision active(country, true);
            const auto prior_country = ctx.country;
            ctx.country = country;
            check(predict(true, 31) == reference && predict(true, 32) == reference &&
                      predict(false, 31) > predict(false, 0) && predict(false, 32) < predict(false, 0),
                  "All candidate seats need the same primary and retaliation skill direction");
            ctx.country = prior_country;
        }
    }
    for (int seat : {-1, 1, 0}) {
        trial.seat = seat;
        trial.correct_counter_skills = seat >= 0;
        check(predict(false, 31) > predict(false, 0) && predict(false, 32) < predict(false, 0),
              "Retain the original attack modifiers");
        if (seat == 0) {
            check(predict(true, 31) == reference && predict(true, 32) == reference,
                  "A counterattack cannot trigger either primary attack modifier");
        } else {
            check(predict(true, 31) > reference && predict(true, 32) < reference,
                  "Off and unrelated seats must retain the existing forecast");
        }
    }
}

void test_peer_order_endpoint(const CombatDefinitions& defs) {
    using namespace oep_detail;
    constexpr int w = 23;
    const int anchor = idx(w, 2, 8), peer = idx(w, 10, 8), goal = idx(w, 13, 8);
    auto tb = make_board(w, 17, true);
    auto& b = tb.pos;
    for (int tile : {anchor, idx(w, 6, 8), peer, idx(w, 3, 5), idx(w, 6, 5),
                     idx(w, 3, 11), idx(w, 6, 11), idx(w, 9, 11)})
        b.tiles[tile].unit = make_unit(b, defs, tile == peer ? 2 : 0, 100);
    for (int y : {3, 7, 12}) for (int x : {1, 4, 7, 9}) {
        const int tile = idx(w, x, y);
        change_territory_owner(b, tile, 1);
        b.tiles[tile].unit = make_unit(b, defs, 0, 80);
    }
    b.tiles[goal].construction = ConstructionSnapshot{0, 2, -1, false, 0, 0, 100, 100};
    FrontOrder order{};
    order.target = goal;
    order.sector = 0;
    enum class View { clear, unseen_target, unseen_path };
    const auto inspect = [&](bool enabled, View view, bool direct) {
        const CandidateDecision active(0, enabled);
        std::vector<std::uint8_t> vis(b.tiles.size(), 1);
        if (view == View::unseen_target) vis[goal] = 0;
        if (view == View::unseen_path)
            for (int y = 0; y < b.grid.height; ++y) vis[idx(w, 11, y)] = 0;
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, &order, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, &order, vis, scan, tiers, anchor, true, {}, ctx) &&
              ctx.initial_state.tile_count == kMaxClusterTiles, "Expected a crowded cluster");
        const auto it = std::find(ctx.friendly_world_tiles.begin(), ctx.friendly_world_tiles.end(), peer);
        check(it != ctx.friendly_world_tiles.end(), "Distant peer missing");
        const int slot = static_cast<int>(it - ctx.friendly_world_tiles.begin());
        const auto& legal = ctx.legal_vacant_world_landings[slot];
        check((std::find(legal.begin(), legal.end(), goal) != legal.end()) == direct, "Unexpected peer reach");
        const auto target = ctx.tile_map.find(goal);
        bool admitted = false;
        for (int i = 1; i < ctx.action_counts[slot]; ++i) {
            const auto& a = ctx.actions[slot][i];
            if (a.kind == OepActionKind::move_only && a.landing_idx == target && !a.requires_vacant_landing)
                admitted = true;
        }
        if (enabled && direct && CandidateDecision::built && order.mission != FrontMission::regroup) {
            check(target >= 0 && ctx.objective_idx == target && admitted, "Peer lost its reachable order endpoint");
            OepClusterConfig solo;
            solo.max_cluster_units = 1;
            ClusterContext single{};
            check(build_cluster_context(b, defs, 0, tb.bounds, &order, vis, scan, tiers, anchor, true, solo, single) &&
                  single.initial_state.friendly_count == 1 && single.objective_idx < 0,
                  "A unit outside the cluster supplied the order endpoint");
        } else {
            check(ctx.objective_idx < 0 && !admitted, "Unexpected remote endpoint");
        }
    };
    inspect(false, View::clear, true);
    inspect(true, View::unseen_target, false);
    inspect(true, View::unseen_path, false);
    inspect(true, View::clear, true);
    order.mission = FrontMission::regroup;
    inspect(true, View::clear, true);
    order.mission = FrontMission::advance;
    b.tiles[peer].unit->movement = 2;
    inspect(true, View::clear, false);
    b.tiles[peer].unit->movement = 6;
    order.mission = FrontMission::defend;
    change_territory_owner(b, goal, 0);
    b.tiles[goal].unit = make_unit(b, defs, 0, 90);
    b.tiles[goal].unit->movement = 0;
    b.tiles[goal].unit->attack_blocked = true;
    inspect(true, View::clear, false);
}

void test_opponent_turn_order(const CombatDefinitions& defs) {
    using namespace oep_detail;
    constexpr int observer = 1, city = 17, anchor = 20, cavalry = 16, infantry = 9;
    const auto occupant = [&](int mounted_seat, int foot_seat, bool visible_foot, bool enabled) {
        const CandidateDecision active(observer, enabled);
        auto tb = make_board(7, 5, true);
        auto& b = tb.pos;
        for (int seat : {2, 3}) {
            b.countries[seat].relationship_group = seat + 1;
            b.diplomacy[{observer, seat}].status = DiplomaticStatus::war;
            b.diplomacy[{0, seat}].status = DiplomaticStatus::military_access;
        }
        b.tiles[city].construction = ConstructionSnapshot{0, 4, -1, false, 0, 0, 100, 100};
        b.tiles[anchor].unit = make_unit(b, defs, 0, 100);
        // Both attackers are hosted on seat 0 territory. Only their actual
        // commanding countries determine when they can enter the city.
        b.tiles[cavalry].unit = make_unit(b, defs, 2, 100);
        b.tiles[infantry].unit = make_unit(b, defs, 0, 80);
        if (mounted_seat) set_guest_country(b, cavalry, mounted_seat);
        if (foot_seat) set_guest_country(b, infantry, foot_seat);
        std::vector<std::uint8_t> vis(b.tiles.size(), 1);
        if (!visible_foot) vis[infantry] = 0;
        const auto scan = scan_board_tactically(b, defs, observer, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, observer, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, observer, tb.bounds, nullptr, vis, scan, tiers, anchor, true, {}, ctx) &&
              ctx.initial_state.enemy_count == (visible_foot ? 2 : 1), "Unexpected visible opponents");
        LocalClusterState reply{};
        simulate_ply2_opponent_turn(ctx, ctx.initial_state, reply);
        const auto& dest = reply.tiles[ctx.tile_map.find(city)];
        check(dest.occupant_side == 2 && dest.occupant_slot >= 0, "No occupation in opponent rollout");
        return ctx.initial_state.tiles[ctx.initial_state.enemies[dest.occupant_slot].tile_idx].world_tile;
    };
    check(occupant(0, 2, true, false) == cavalry, "Disabled control changed");
    check(occupant(2, 2, true, true) == cavalry, "Lost tactical ordering within one country");
    check(occupant(0, 2, false, true) == cavalry, "Unseen guest preempted a visible unit");
    if (CandidateDecision::built) {
        check(occupant(0, 2, true, true) == infantry, "Seat 0 acted before seat 2 after seat 1");
        check(occupant(3, 2, true, true) == infantry, "Seat 3 acted before seat 2");
        check(occupant(2, 3, true, true) == cavalry, "Reversing enemy commands did not reverse the reply");
    }
}

void test_entry_bound() {
    using namespace oep_detail;
    ClusterContext ctx{};
    auto& st = ctx.initial_state;
    ctx.theater_rollout = ctx.dynamic_battlefield = true;
    st.tile_count = 4;
    st.enemy_count = 1;
    st.friendly_count = 3;
    auto& site = st.tiles[3];
    site.occupant_side = 2;
    site.occupant_slot = 0;
    auto& enemy = st.enemies[0];
    enemy.tile_idx = 3;
    for (int f : {1, 2}) {
        st.friendlies[f].tile_idx = static_cast<std::int8_t>(f);
        ctx.action_counts[f] = 2;
        ctx.actions[f][1] = {OepActionKind::attack_only, -1, 3};
    }
    OepAction entry{OepActionKind::move_only, 3};
    entry.requires_vacant_landing = true;
    std::uint32_t seed = 71237;
    auto pick = [&](unsigned limit) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<int>(seed % limit);
    };
    auto vary = [&](SimUnit& u) {
        u.strength = static_cast<std::int16_t>(1 + pick(180));
        u.max_strength = 180;
        u.grade = static_cast<std::int8_t>(pick(3));
        u.morale = static_cast<std::int8_t>(pick(5) - 3);
        u.veteran_level = static_cast<std::int8_t>(pick(6));
        u.category = static_cast<ArmyCategory>(pick(5));
        u.army_type = static_cast<std::int8_t>(pick(2) ? 12 : 21);
        u.weapon = static_cast<std::int8_t>(pick(6));
        u.min_attack = static_cast<std::int16_t>(pick(16));
        u.max_attack = static_cast<std::int16_t>(pick(2) ? u.min_attack : pick(24));
        u.cmd_cat_ability = static_cast<std::int16_t>(pick(9) - 2);
        u.equip_attack = static_cast<std::int16_t>(pick(12));
        u.equip_defense = static_cast<std::int16_t>(pick(12));
        u.equipment = static_cast<OrdnanceId>(pick(8));
        u.has_skill_16 = pick(2) != 0;
        u.has_skill_4 = pick(2) != 0;
        u.has_skill_31 = pick(2) != 0;
        u.has_skill_32 = pick(2) != 0;
        u.use_full_strength_rolls = pick(2) != 0;
    };
    int cleared = 0, rejected = 0;
    for (int k = 0; k < 65536; ++k) {
        for (auto* u : {&st.friendlies[1], &st.friendlies[2], &enemy}) vary(*u);
        site.construction_type = static_cast<std::int8_t>(pick(6) - 1);
        site.terrain_id = static_cast<std::int8_t>(pick(2));
        site.installation = static_cast<std::int8_t>(pick(4) - 1);
        const bool excluded = impossible_entry(ctx, 0, entry);
        rejected += excluded;
        // Evaluate two actual forecast hits, including reduced rolls after
        // the first. A conservative bound may only err toward retaining a move.
        for (int f : {1, 2}) {
            auto& actor = st.friendlies[f];
            actor.strength = static_cast<std::int16_t>(1 + pick(actor.strength));
            st.tiles[f].vegetation = static_cast<std::int8_t>(pick(2));
            st.tiles[f].terrain_id = static_cast<std::int8_t>(pick(2));
            if (f == 2) enemy.morale = -3;
            const int harm = sim_expected_one_way_damage(ctx, st, f, 3, actor, enemy, 1, 2, false);
            if (harm >= enemy.strength) {
                check(!excluded, "A reachable clearance was rejected");
                ++cleared;
                break;
            }
            enemy.strength = static_cast<std::int16_t>(enemy.strength - harm);
        }
    }
    check(cleared > 0 && rejected > 0, "Expected both outcomes of the clearance comparison");
}

void test_reserved_move(const CombatDefinitions& defs) {
    using namespace oep_detail;
    const CandidateDecision active(0, true);
    auto tb = make_board(9, 7, true);
    auto& b = tb.pos;
    constexpr int mover = 30, town = 31, peer = 21;
    b.tiles[mover].unit = make_unit(b, defs, 2, 100);
    b.tiles[peer].unit = make_unit(b, defs, 1, 100);
    b.tiles[town].unit = make_unit(b, defs, 0, 100);
    b.tiles[town].construction = ConstructionSnapshot{0, 1, -1, false, 0, 0, 100, 100};
    auto vis = compute_theater_visibility(b, defs, 0);
    const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
    const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
    ClusterContext ctx{};
    check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, mover, true, {}, ctx) &&
          ctx.initial_state.friendly_count == 2 && ctx.action_counts[0] == kMaxUnitActions &&
          ctx.friendly_world_tiles[0] == mover && ctx.friendly_world_tiles[1] == peer,
          "Expected a full portfolio and a second actor");
    const auto dst = ctx.tile_map.find(town);
    int slot = -1;
    for (int i = 1; i < kMaxUnitActions; ++i) {
        const auto& a = ctx.actions[0][i];
        if (a.kind == OepActionKind::move_only && a.landing_idx == dst) slot = i;
    }
    check(slot > 0, "Expected a conditional entry");
    auto& entry = ctx.actions[0][slot];
    check(impossible_entry(ctx, 0, entry), "One ordinary strike cannot empty the town");
    const auto old = entry;
    const auto incumbent = make_baseline_greedy_genome(ctx);
    // Only the mover supplies new landings. The peer keeps all of its old actions.
    ctx.legal_vacant_world_landings[1].clear();
    int attempt = 0;
    LocalClusterState scratch{};
    auto trial = [&](unsigned first, unsigned deep, int minimum, int paid, bool swap) {
        ++attempt;
        auto leader = incumbent;
        leader.rank_key = minimum;
        OepClusterDiagnostics counts{};
        review_vacant_moves(ctx, vis, first, deep, leader, scratch, &counts);
        check(counts.total_ply1_evals == paid && counts.total_ply2_evals <= paid &&
              counts.total_ply3_evals <= paid, "Paired credit mismatch at case " + std::to_string(attempt) +
              ", used " + std::to_string(counts.total_ply1_evals));
        if (swap) {
            check(entry.is_filler && entry.landing_idx != dst && leader.rank_key > minimum &&
                  !entry.requires_vacant_landing && leader.action_idx[0] == slot && !leader.blitz_idx[0] &&
                  leader.action_idx[1] == incumbent.action_idx[1] && leader.order == incumbent.order &&
                  action_to_live_plan(ctx, b, defs, 0, vis, 0, entry), "Expected a legal, single-slot improvement");
            entry = old;
        } else {
            check(entry.landing_idx == dst && leader.action_idx == incumbent.action_idx &&
                  leader.rank_key == minimum, "An unsuccessful trial must restore the portfolio");
        }
    };
    // Synthetic rank sentinels exercise both branches without fixing a preferred move.
    constexpr int low = -1000000000;
    trial(0, 1, low, 0, false);
    trial(1, 0, low, 0, false);
    trial(1, 1, -low, 1, false);
    trial(1, 1, low, 1, true);
    ctx.directive_target = town;
    trial(1, 1, low, 0, false);
    ctx.directive_target = -1;
    ctx.objective_idx = dst;
    trial(1, 1, low, 0, false);
    ctx.objective_idx = -1;
    ctx.surge.entry_action = 1;
    trial(1, 1, low, 0, false);
    ctx.surge.entry_action = -1;
    entry.is_city_relief = true;
    trial(1, 1, low, 0, false);
    entry = old;
    ctx.support.any = true;
    trial(1, 1, low, 0, false);
    ctx.support.any = false;
    const auto type = ctx.initial_state.friendlies[1].army_type;
    ctx.initial_state.friendlies[1].army_type = 13;
    trial(1, 1, low, 0, false);
    ctx.initial_state.friendlies[1].army_type = type;
    --ctx.action_counts[0];
    trial(1, 1, low, 0, false);
    ++ctx.action_counts[0];
    ctx.theater_rollout = false;
    trial(1, 1, low, 0, false);
    ctx.theater_rollout = true;
    ctx.legal_vacant_world_landings[0].clear();
    trial(1, 1, low, 0, false);
}

void test_clear_then_blitz(const CombatDefinitions& defs) {
    using namespace oep_detail;
    const CandidateDecision active(0, true);
    // The peer empties the town. The mover may then enter directly,
    // or first defeat either of two neighbors to earn a follow-through.
    enum class Route { strike_other, strike_blocker, primary };
    enum class Bypass { absent, affordable, expensive, unseen };
    for (auto bypass : {Bypass::absent, Bypass::affordable, Bypass::expensive, Bypass::unseen})
    for (auto route : {Route::strike_other, Route::strike_blocker, Route::primary}) {
        const bool clear = route == Route::strike_blocker, follow = route != Route::primary;
        auto tb = make_board(7, 5, true);
        auto& b = tb.pos;
        constexpr int left = 15, mover = 16, blocker = 17, town = 18, peer = 19;
        for (int i = 0; i < b.grid.tile_count(); ++i) {
            auto& t = b.tiles[i];
            t.active = (i >= left && i <= peer) || (bypass != Bypass::absent && i >= 8 && i <= 12);
            if (i < left && bypass == Bypass::expensive) t.movement_cost = 3;
        }
        change_territory_owner(b, left, 1);
        change_territory_owner(b, peer, 0);
        b.tiles[mover].unit = make_unit(b, defs, 2, 100);
        b.tiles[peer].unit = make_unit(b, defs, 1, 100);
        for (int i : {left, blocker, town}) b.tiles[i].unit = make_unit(b, defs, 0, 1);
        b.tiles[town].construction = ConstructionSnapshot{0, 1, -1, false, 0, 0, 100, 100};
        auto vis = compute_theater_visibility(b, defs, 0);
        if (bypass == Bypass::unseen) std::fill(vis.begin() + 8, vis.begin() + 13, std::uint8_t{0});
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, mover, true, {}, ctx) &&
              ctx.initial_state.friendly_count == 2 && ctx.initial_state.enemy_count == 3 &&
              ctx.friendly_world_tiles[0] == mover && ctx.friendly_world_tiles[1] == peer,
              "Missing participants in the clearance sequence");
        const auto dst = ctx.tile_map.find(town);
        const int strike = clear ? blocker : left;
        OepGenome g{};
        g.order[0] = 1;
        g.order[1] = 0;
        for (int u : {1, 0}) {
            for (int a = 1; a < ctx.action_counts[u]; ++a) {
                const auto& act = ctx.actions[u][a];
                if (act.kind == OepActionKind::attack_only && act.target_idx == ctx.tile_map.find(u ? town : strike))
                    g.action_idx[u] = static_cast<std::int8_t>(a);
            }
            check(g.action_idx[u] > 0, "Missing stationary strike");
        }
        for (int k = 1; k < ctx.blitz_counts[0]; ++k) {
            const auto& opt = ctx.blitz_options[0][k];
            if (opt.kind == OepActionKind::move_only && opt.dest_idx == dst)
                g.blitz_idx[0] = static_cast<std::int8_t>(k);
        }
        check(g.blitz_idx[0] > 0, "Missing conditional follow-through");
        if (!follow) {
            g.action_idx[0] = g.blitz_idx[0] = 0;
            for (int a = 1; a < ctx.action_counts[0]; ++a) {
                const auto& action = ctx.actions[0][a];
                if (action.kind == OepActionKind::move_only && action.landing_idx == dst && !action.surge_entry)
                    g.action_idx[0] = static_cast<std::int8_t>(a);
            }
            check(g.action_idx[0] > 0, "Missing primary entry");
            const auto& entry = ctx.actions[0][g.action_idx[0]];
            check(impossible_entry(ctx, 0, entry) == (bypass != Bypass::affordable),
                  "One strike can clear the town alone, never both required sites");
            if (bypass == Bypass::absent) {
                // Even offering two independent strikes as alternatives to the same
                // actor cannot pay twice. A conditional second strike changes that.
                auto& hit = ctx.actions[1][1];
                const auto saved = hit;
                ctx.actions[1][1] = ctx.actions[1][g.action_idx[1]];
                const auto second = ctx.actions[1][2];
                const int n = ctx.action_counts[1];
                ctx.action_counts[1] = 3;
                ctx.actions[1][2] = hit;
                ctx.actions[1][2].target_idx = ctx.tile_map.find(blocker);
                check(impossible_entry(ctx, 0, entry), "A peer cannot spend two alternatives");
                auto& unit = ctx.initial_state.friendlies[1];
                const auto kind = unit.category;
                unit.category = ArmyCategory::cavalry;
                const auto opt = ctx.blitz_options[1][1];
                const int follow_count = ctx.blitz_counts[1];
                ctx.blitz_counts[1] = 2;
                ctx.blitz_options[1][1] = {OepActionKind::attack_only, ctx.tile_map.find(blocker)};
                check(!impossible_entry(ctx, 0, entry), "A possible follow-through must survive");
                unit.category = kind;
                ctx.blitz_options[1][1] = opt;
                ctx.blitz_counts[1] = follow_count;
                ctx.action_counts[1] = n;
                ctx.actions[1][2] = second;
                hit = saved;
            }
        }
        LocalClusterState result{};
        const auto metrics = simulate_ply1_genome(ctx, g, result);
        const bool forecast = result.friendlies[0].tile_idx == dst;
        check(metrics.blitz_kills == static_cast<int>(follow) &&
              (!follow || !result.tiles[ctx.tile_map.find(strike)].occupant_side) &&
              result.tiles[dst].occupant_side != 2, "Missing simulated clearance");
        apply_plan(tb, defs, 0, AiPlan{-1, peer, town, -1, AiPlanKind::attack});
        if (follow) apply_plan(tb, defs, 0, AiPlan{-1, mover, strike, -1, AiPlanKind::attack});
        check(!b.tiles[town].unit && (!follow || !b.tiles[strike].unit), "Expected settled clearances");
        const auto move = execute_movement(b, defs, 0, mover, town, tb.battle,
                                           tb.battle_rng, tb.platform_rng, true, &tb.hq, vis);
        const bool applied = move.status == MovementStatus::applied;
        check(applied == (clear || bypass == Bypass::affordable) &&
              (applied || move.status == MovementStatus::unreachable), "Unexpected route on the reference board");
        check(applied == forecast, "A vacant destination alone cannot authorize a follow-through");
    }
}

void test_blitz_entry(const CombatDefinitions& defs) {
    using namespace oep_detail;
    // Same attack and board from both perspectives. The defeated holder
    // opens a tile, but only the movement rules can make it reachable.
    int mismatches = 0;
    for (bool relations : {false, true}) for (bool sea : {false, true})
    for (bool transport : {false, true}) for (bool blocked : {false, true}) {
        auto tb = make_board(4, 3, true);
        auto& b = tb.pos;
        if (!relations) b.diplomacy.clear();
        constexpr int source = 5, target = 6;
        // No third tile from which the opponent could move and then hit.
        for (int tile = 0; tile < b.grid.tile_count(); ++tile)
            b.tiles[tile].active = tile == source || tile == target;
        auto& site = b.tiles[target];
        site.terrain_id = sea ? 1 : 0;
        site.movement_cost = sea ? 1 : 2;
        site.construction = ConstructionSnapshot{sea ? 3 : 0, 1, -1, false, 0, 0, 100, 100};
        site.sea_blocked_edges = blocked ? 63 : 0;
        site.unit = make_unit(b, defs, sea ? 4 : 0, 1);
        b.tiles[source].unit = make_unit(b, defs, 2, 100);
        b.tiles[source].unit->transported = transport;
        auto live = tb;
        apply_plan(live, defs, 0, AiPlan{-1, source, target, -1, AiPlanKind::attack});
        check(!live.pos.tiles[target].unit && live.pos.tiles[source].unit->movement > 0, "Expected stationary kill");
        const auto move = execute_movement(live.pos, defs, 0, source, target, live.battle, live.battle_rng,
                                           live.platform_rng, true, &live.hq);
        const bool allowed = move.status == MovementStatus::applied;
        check(allowed == (!sea || (transport && !blocked)), "Unexpected live port access");
        for (int observer : {0, 1}) {
            const CandidateDecision active(observer, true);
            const auto vis = compute_theater_visibility(b, defs, observer);
            const auto scan = scan_board_tactically(b, defs, observer, tb.bounds, vis, nullptr);
            const auto tiers = classify_unit_tiers_with_scan(b, defs, observer, tb.bounds, nullptr, vis, scan);
            ClusterContext ctx{};
            check(build_cluster_context(b, defs, observer, tb.bounds, nullptr, vis, scan, tiers,
                                        observer ? target : source, true, {}, ctx) &&
                  ctx.initial_state.friendly_count == 1 && ctx.initial_state.enemy_count == 1,
                  "Expected both actors in the cluster");
            const auto dst = ctx.tile_map.find(target);
            bool entered = false;
            if (observer) {
                LocalClusterState result{};
                simulate_ply2_opponent_turn(ctx, ctx.initial_state, result);
                check(!result.friendlies[0].alive, "Missing enemy blitz kill");
                entered = result.enemies[0].tile_idx == dst;
            } else {
                ctx.root_potential.slots = 1;
                LeafEndpoints end{};
                simulate_ply3_friendly_continuation(ctx, ctx.initial_state, &end);
                check(end.horizon == 3, "Missing friendly continuation");
                entered = end.tile[0] == dst;
            }
            if (entered != allowed) {
                std::cerr << "blitz ply=" << (observer ? 2 : 3) << " relations=" << relations
                          << " sea=" << sea << " transport=" << transport
                          << " blocked=" << blocked << " live=" << allowed << " simulated=" << entered << "\n";
                ++mismatches;
            }
        }
    }
    check(!mismatches, "Simulated blitz entered an unreachable site or missed a legal occupation");
}

// Opponents reset before their next theater settlement. Friendly continuations
// use the supplied branch until the intervening settlement can be modeled.
void test_conditional_turn_refresh(const CombatDefinitions& base) {
    using namespace oep_detail;
    struct Case {
        int type;
        OrdnanceId gear;
        int isolation;
        int budget;
    };
    constexpr Case cases[]{
        {3, OrdnanceId::none, 0, 3},
        {3, OrdnanceId::gribeauval_carriage, 0, 4},
        {3, OrdnanceId::gribeauval_carriage, 2, 3},
        {3, OrdnanceId::none, 3, 1},
        {3, OrdnanceId::none, 4, 1},
        {4, OrdnanceId::copper_sheathing, 1, 4},
        {4, OrdnanceId::copper_sheathing, 4, 1},
    };
    for (const auto& c : cases) {
        auto defs = base;
        defs.armies[c.type].movement = 3;
        auto tb = make_board(9, 5, true);
        auto& b = tb.pos;
        const bool ship = defs.armies[c.type].category == ArmyCategory::navy;
        for (int i = 0; i < 45; ++i)
            b.tiles[i].terrain_id = ((i >= 12 && i <= 15) == ship) ? 1 : 0;
        b.tiles[12].unit = make_unit(b, defs, c.type, 100);
        b.tiles[15].unit = make_unit(b, defs, c.type, 100);
        auto& mover = *b.tiles[12].unit;
        mover.equipment = c.gear;
        mover.turns_isolated = c.isolation;
        mover.movement = 1;
        const std::vector<std::uint8_t> vis(b.tiles.size(), 1);
        const auto original = b;
        auto refreshed = mover;
        begin_unit_turn(refreshed, defs, b.countries.at(0), tb.battle.round + 1);
        check(refreshed.movement == c.budget, "Conditional refresh disagrees with the unit contract");
        auto destinations = [&](const auto& unit) {
            auto v = query_movement(b, defs, 12, unit, {0, true, -1, vis}).destinations;
            std::sort(v.begin(), v.end());
            return v;
        };
        auto supplied = mover;
        supplied.turns_isolated = 0;
        begin_unit_turn(supplied, defs, b.countries.at(0), tb.battle.round + 1);
        auto current = destinations(mover);
        auto future = destinations(refreshed);
        check(!current.empty() && !future.empty(), "Real corridor must afford a first step");
        if (!ship) {
            check((std::find(future.begin(), future.end(), 14) != future.end()) == (c.budget == 4),
                  "Equipment and isolation decide the far stop");
        }
        for (int dst : {13, 14}) {
            auto actual = tb;
            actual.pos.tiles[12].unit = refreshed;
            const auto moved = execute_movement(actual.pos, defs, 0, 12, dst, actual.battle,
                                                actual.battle_rng, actual.platform_rng);
            const bool reachable = std::find(future.begin(), future.end(), dst) != future.end();
            check(reachable == (moved.status == MovementStatus::applied), "Unit reset and settlement disagree");
        }
        for (int observer : {0, 1}) {
            for (bool active : {false, true}) {
                const CandidateDecision scope(observer, active);
                const auto scan = scan_board_tactically(b, defs, observer, tb.bounds, vis, nullptr);
                const auto tiers = classify_unit_tiers_with_scan(b, defs, observer, tb.bounds, nullptr, vis, scan);
                ClusterContext ctx{};
                check(build_cluster_context(b, defs, observer, tb.bounds, nullptr, vis, scan, tiers,
                                            observer ? 15 : 12, false, {}, ctx), "Expected a visible corridor");
                const auto& st = ctx.initial_state;
                check(st.friendly_count == 1 && st.enemy_count == 1, "Expected both parties to be represented");
                auto u = observer ? st.enemies[0] : st.friendlies[0];
                check(u.movement == mover.movement, "Never refresh the current turn in advance");
                const auto& next = observer ? refreshed : supplied;
                check(u.max_movement == (active && CandidateDecision::built ? next.movement : 3),
                      "Projected next-turn allowance disagrees with the observed unit reset");
                if (!ctx.theater_rollout) continue;
                auto projected = [&] {
                    std::array<std::int8_t, kMaxClusterTiles> vacant{};
                    int n = sim_reachable_vacant_tiles(ctx, st, u, observer ? 2 : 1, vacant);
                    std::vector<int> result;
                    for (int i = 0; i < n; ++i) result.push_back(st.tiles[vacant[i]].world_tile);
                    std::sort(result.begin(), result.end());
                    return result;
                };
                check(projected() == current, "Upcoming reset changed a current legal stop");
                u.movement = u.max_movement;
                check(projected() == destinations(next), "Projection after reset disagrees with legal stops");
            }
        }
        check(b == original, "Conditional projection changed a live formation");
    }
}

// A visible formation two turns out of supply has not settled a third time
// when it next becomes active. Affordability changes before the first shot.
void test_first_ply_supply(const CombatDefinitions& defs) {
    using namespace oep_detail;
    // One eight-step corridor. The last step is affordable exactly when
    // the enemy on the far bank is no longer projecting a screen.
    auto tb = make_board(19, 3, true);
    auto& b = tb.pos;
    constexpr int depot = 19, end = 27, foe = 28;
    for (int id = 0; id < b.grid.tile_count(); ++id)
        b.tiles[id].active = id >= depot && id <= foe;
    b.tiles[depot].construction = ConstructionSnapshot{0, 1};
    b.tiles[end].unit = make_unit(b, defs, 0, 100);
    b.tiles[end].unit->turns_isolated = 2;
    b.tiles[foe].unit = make_unit(b, defs, 0, 100);
    check(!supply::screen_range(b.tiles[depot], defs), "Empty hub must not screen");
    const auto context = [&] {
        ClusterContext c{};
        c.board = &b;
        c.defs = &defs;
        c.grid = b.grid;
        c.country = 0;
        c.theater_rollout = CandidateDecision::built;
        c.screen_range[0] = supply::screen_range(b.tiles[foe], defs);
        auto& st = c.initial_state;
        for (int id = depot; id <= foe; ++id) {
            const auto slot = static_cast<std::int8_t>(st.tile_count++);
            c.tile_map.insert(id, slot);
            c.observed[slot] = true;
            st.tiles[slot].world_tile = id;
            st.tiles[slot].owner_side = id == foe ? 2 : 1;
        }
        st.friendly_count = st.enemy_count = 1;
        st.friendlies[0] = make_sim_unit(b, defs, end, 8, *b.tiles[end].unit, 0, true, false, c.theater_rollout);
        st.enemies[0] = make_sim_unit(b, defs, foe, 9, *b.tiles[foe].unit, 1, false, false, c.theater_rollout);
        st.tiles[8].occupant_side = 1;
        st.tiles[9].occupant_side = 2;
        st.tiles[8].occupant_slot = st.tiles[9].occupant_slot = 0;
        return c;
    };
    auto ctx = context();
    const auto first = ctx.initial_state;
    const auto root = b;
    auto gone = first;
    gone.enemies[0].alive = false;
    gone.tiles[9].occupant_side = 0;
    gone.tiles[9].occupant_slot = -1;
    LocalClusterState out{};
    SupplyMemo memo{};
    const auto query = [&](const LocalClusterState& branch, int expected) {
        const auto before = branch;
        prepare_opponent_state(ctx, branch, out, &memo);
        LocalClusterState fresh{};
        prepare_opponent_state(ctx, branch, fresh, nullptr);
        auto desired = branch;
        if (CandidateDecision::built) desired.friendlies[0].max_movement = static_cast<std::int16_t>(expected);
        check(out == fresh && fresh == desired && branch == before, "Sibling reused the wrong supply state");
    };
    for (bool present : {true, false, false, true}) {
        auto real = b;
        if (!present) real.tiles[foe].unit.reset();
        settle_theater_support(real, defs, 0);
        const auto& u = real.tiles[end].unit.value();
        check(u.turns_isolated == (present ? 3 : 0), "Wrong authoritative isolation");
        real.tiles[foe].unit.reset(); // The response comes too late to change the settlement.
        begin_country_turn(real, defs, 0, 5);
        const int actual = real.tiles[end].unit->movement;
        check(actual == (present ? 2 : 4), "Wrong authoritative reset");
        query(present ? first : gone, actual);
    }
    auto spent = first;
    spent.friendlies[0].movement = 0;
    spent.friendlies[0].attack_blocked = true;
    query(spent, 2);
    spent.enemies[0].morale = -3;
    query(spent, 4);
    spent.enemies[0].morale = 0;
    spent.enemies[0].fort_cooldown = 1;
    query(spent, 4);
    spent.enemies[0].fort_cooldown = 0;
    spent.enemies[0].transported = true;
    query(spent, 4);
    auto stale = first;
    stale.friendlies[0].tile_idx = -1;
    query(stale, 4);
    stale.friendlies[0].tile_idx = 10;
    query(stale, 4);
    stale = first;
    stale.tiles[8].world_tile = -1;
    query(stale, 4);
    check(root == b && first == ctx.initial_state, "Projection mutated the root");
    // A new observation always gets a new memo. Unseen disruptions cannot
    // be used to exclude paths, including when the unit stands on a port.
    auto next = [&] { ctx = context(); memo = {}; };
    b.tiles[depot].industry_disrupted = true;
    next();
    query(gone, 2);
    next();
    ctx.observed[0] = false;
    query(gone, 4);
    b.tiles[depot].industry_disrupted = false;
    b.tiles[depot+4].fire = 1;
    next();
    query(gone, 2);
    next();
    ctx.observed[4] = false;
    query(gone, 4);
    b.tiles[end].terrain_id = 1;
    next();
    query(gone, 2);
    b.tiles[end].construction = ConstructionSnapshot{3, 1};
    next();
    query(gone, 4);
    b.tiles[end].construction->durability = 29;
    next();
    query(gone, 2);
}


// Identical target, screens and surviving opponents. A different route
// by a different actor can reconnect an isolated formation. No route
// details or resulting territory are copied into the real position.
void test_route_supply(const CombatDefinitions& base) {
    using namespace oep_detail;
    auto defs = base;
    defs.terrain_movement[0] = 1;
    const CandidateDecision active(0, true);
    auto original = make_board(19, 3, true);
    auto& b = original.pos;
    constexpr int depot = 19, end = 27, start = 23, bank = 24;
    for (int i = 0; i < b.grid.tile_count(); ++i) b.tiles[i].active = i >= depot && i <= end;
    b.tiles[depot].construction = ConstructionSnapshot{0, 1};
    b.tiles[end].unit = make_unit(b, defs, 0, 100);
    b.tiles[end].unit->turns_isolated = 2;
    b.tiles[start].unit = make_unit(b, defs, 0, 100);
    b.tiles[start].unit->movement = 2;
    change_territory_owner(b, bank, 1);
    b.tiles[28].construction = ConstructionSnapshot{0, 1}; // Other country survives a capture.
    b.tiles[28].active = true;
    ClusterContext ctx{};
    ctx.board = &b;
    ctx.defs = &defs;
    ctx.grid = b.grid;
    ctx.country = 0;
    ctx.inf_move_cost = 1;
    ctx.theater_rollout = CandidateDecision::built;
    auto& st = ctx.initial_state;
    for (int id = depot; id <= end; ++id) {
        const auto slot = static_cast<std::int8_t>(st.tile_count++);
        ctx.tile_map.insert(id, slot);
        st.tiles[slot].world_tile = id;
        st.tiles[slot].owner_side = id == bank ? 2 : 1;
        // Even an unobserved land flag is public.
        ctx.observed[slot] = id != bank;
    }
    for (int id : {end, start}) {
        const auto slot = static_cast<std::int8_t>(id - depot);
        const auto f = static_cast<std::int8_t>(st.friendly_count++);
        st.friendlies[f] = make_sim_unit(b, defs, id, slot, *b.tiles[id].unit, 0, true, false, ctx.theater_rollout);
        st.tiles[slot].occupant_side = 1;
        st.tiles[slot].occupant_slot = f;
    }
    SupplyMemo cache{};
    const auto trial = [&](int to, bool open) {
        const auto initial = b;
        auto live = original;
        auto s1 = st;
        if (to != start) {
            check(sim_execute_move(ctx, s1, 1, 1, ctx.tile_map.find(to)), "Forecast route");
            const auto status = execute_movement(live.pos, defs, 0, start, to, live.battle, live.battle_rng,
                                                 live.platform_rng, true, &live.hq).status;
            check(status == MovementStatus::applied, "Real route");
        }
        settle_theater_support(live.pos, defs, 0);
        const auto& actual = *live.pos.tiles[end].unit;
        check((actual.supply_cost == 8) == open && (actual.supply_cost < 0) != open, "Unexpected settlement");
        const auto before = s1;
        LocalClusterState reused{}, fresh{};
        prepare_opponent_state(ctx, s1, reused, &cache);
        prepare_opponent_state(ctx, s1, fresh, nullptr);
        if (CandidateDecision::built)
            s1.friendlies[0].max_movement = static_cast<std::int16_t>(refreshed_movement(actual, defs));
        check(fresh == reused && fresh == s1, "Wrong transfer envelope or memo key");
        check(initial == b && before.friendlies[0] == st.friendlies[0], "Forecast modified original");
    };
    trial(start, false);
    trial(25, true);  // Cross the bank, no flag on either endpoint changes.
    trial(21, false); // Same actor moves the same distance the other way.
    trial(bank, true);
    trial(start, false);

    auto lost = st;
    lost.friendlies[1].alive = false;
    lost.friendlies[1].tile_idx = -1;
    LocalClusterState out{};
    prepare_opponent_state(ctx, lost, out, &cache);
    check(out == lost, "Country transfer cannot be excluded");
    // A zero cost away from the bank can defeat the bound on step count.
    ctx.inf_move_cost = 0;
    auto moved = st;
    check(sim_execute_move(ctx, moved, 1, 1, 2), "Free route");
    cache = {};
    prepare_opponent_state(ctx, moved, out, &cache);
    check(out == moved, "Unknown length must not imply a closed gate");
    b.diplomacy.at(make_diplomatic_key(0, 1)).status = DiplomaticStatus::neutral;
    cache = {};
    prepare_opponent_state(ctx, moved, out, &cache);
    check(!CandidateDecision::built || out.friendlies[0].max_movement == 2, "Neutral land cannot be claimed");
    b.diplomacy.at(make_diplomatic_key(0, 1)).status = DiplomaticStatus::military_access;
    cache = {};
    prepare_opponent_state(ctx, moved, out, &cache);
    check(out == moved, "Passage does not require ownership");

    // Same adjacent endpoint. A river on the direct edge lets the
    // previously discovered bank improve the pending movement label.
    b.diplomacy.at(make_diplomatic_key(0, 1)).status = DiplomaticStatus::war;
    ctx.inf_move_cost = 1;
    b.tiles[start].unit->movement = st.friendlies[1].movement = 3;
    constexpr int across = 43;
    b.tiles[across].active = true;
    const auto slot = static_cast<std::int8_t>(st.tile_count);
    ctx.tile_map.insert(across, slot);
    ctx.observed[slot] = true;
    st.tiles[slot].world_tile = across;
    st.tiles[slot].owner_side = 1;
    st.tile_count = slot + 1;
    cache = {};
    trial(across, false);
    b.tiles[across].river_edges = 1 << 4;
    b.tiles[start].river_edges = 1 << 1;
    cache = {};
    trial(across, true);
    b.tiles[across].bridge_edges[0] = 1 << 4;
    b.tiles[start].bridge_edges[0] = 1 << 1;
    cache = {};
    trial(across, false);

    // A free suffix starts one tile beyond a one-point paid prefix.
    // The first free tile is not in the radius-one square.
    b.tiles[across].active = false;
    b.tiles[start].unit = make_unit(b, defs, 2, 100);
    b.tiles[start].unit->movement = 1;
    st.friendlies[1] = make_sim_unit(b, defs, start, 4, *b.tiles[start].unit, 0, true, false, ctx.theater_rollout);
    b.tiles[bank].movement_cost = 1;
    b.tiles[25].movement_cost = b.tiles[26].movement_cost = 0;
    cache = {};
    trial(26, true);

    // A public dock with no host cannot be used for transshipment,
    // whereas lack of a visible ship at sea cannot prove passage.
    auto sea = make_board(19, 3, true);
    auto& ocean = sea.pos;
    for (int id = 0; id < ocean.grid.tile_count(); ++id) {
        auto& cell = ocean.tiles[id];
        cell.active = id >= depot && id <= end;
        if (id > depot && id <= end) {
            cell.terrain_id = 1;
            change_territory_owner(ocean, id, {});
        }
    }
    ocean.tiles[depot].construction = ConstructionSnapshot{0, 1};
    ocean.tiles[20].construction = ConstructionSnapshot{3, 1};
    change_territory_owner(ocean, end, 0);
    ocean.tiles[end].unit = make_unit(ocean, defs, 4, 100);
    ocean.tiles[end].unit->turns_isolated = 2;
    ctx = ClusterContext{};
    ctx.board = &ocean;
    ctx.defs = &defs;
    ctx.grid = ocean.grid;
    ctx.country = 0;
    ctx.theater_rollout = CandidateDecision::built;
    for (int id = depot; id <= end; ++id) {
        const auto index = static_cast<std::int8_t>(st.tile_count++);
        st.tiles[index].world_tile = id;
        ctx.tile_map.insert(id, index);
        ctx.observed[index] = id != bank;
    }
    st.friendly_count = 1;
    st.friendlies[0] = make_sim_unit(ocean, defs, end, 8, *ocean.tiles[end].unit, 0, true, false, ctx.theater_rollout);
    const auto decide = [&] {
        auto live = ocean;
        settle_theater_support(live, defs, 0);
        prepare_opponent_state(ctx, st, out, nullptr);
        return std::pair{out.friendlies[0].max_movement, live.tiles[end].unit->supply_cost};
    };
    const auto closed = decide();
    check(closed.second < 0 && (!CandidateDecision::built || closed.first == st.friendlies[0].isolated_reset),
          "Unowned dock diverted supplies");
    change_territory_owner(ocean, 20, 0);
    ocean.tiles[20].industry_disrupted = true; // This port cannot itself supply.
    const auto own = decide();
    // The legacy binary predates the own-port correction (3f0f162).
    check(own.second == (CandidateDecision::built ? 8 : -1), "Own dock baseline changed");
    // Use the same passage rule in both binaries for the actual fog pair.
    ocean.countries[2].relationship_group = 1;
    ocean.diplomacy[make_diplomatic_key(0, 2)].status = DiplomaticStatus::military_access;
    change_territory_owner(ocean, 20, 2);
    const auto permitted = decide();
    check(permitted.second == 8 && permitted.first == st.friendlies[0].max_movement, "Shared dock closed");
    change_territory_owner(ocean, bank, 1);
    ocean.tiles[bank].unit = make_unit(ocean, defs, 4, 100);
    const auto unseen = decide();
    check(unseen.first == permitted.first && unseen.second < 0, "Hidden ship leaked through a sea flag");
}

void test_theater_reset_phase(const CombatDefinitions& base) {
    using namespace oep_detail;
    if (!CandidateDecision::built) return;
    auto defs = base;
    defs.armies[4].movement = 3;
    auto tb = make_board(11, 5, true);
    auto& b = tb.pos;
    for (int t = 24; t <= 28; ++t) b.tiles[t].terrain_id = 1;
    constexpr int source = 28, other = 24, farther = 25, nearer = 26;
    b.tiles[source].unit = make_unit(b, defs, 4, 100);
    b.tiles[other].unit = make_unit(b, defs, 4, 100);
    b.tiles[source].unit->turns_isolated = 2;
    b.tiles[source].unit->movement = 0;
    auto later = b;
    const CandidateDecision active(0, true);
    begin_country_turn(later, defs, 1, tb.battle.round);
    const auto& reset = later.tiles[source].unit.value();
    check(reset.turns_isolated == 2 && reset.movement == 2, "An opponent must not settle twice at turn start");
    std::vector<std::uint8_t> vis(b.tiles.size(), 1);
    const auto actual = query_movement(later, defs, source, {1, true, -1, vis});
    check(actual.path_to(farther).empty() && !actual.path_to(nearer).empty(), "Ship cannot afford a third step");
    auto project = [&](const CombatSnapshot& root) {
        const auto scan = scan_board_tactically(root, defs, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(root, defs, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(root, defs, 0, tb.bounds, nullptr, vis, scan, tiers,
                                    other, false, {}, ctx), "Ship should have an opponent");
        return ctx;
    };
    auto ctx = project(b);
    auto& st = ctx.initial_state;
    check(st.enemy_count == 1 && st.enemies[0].max_movement == reset.movement, "Expired movement in a reply");
    check(ply2_has_active_threat(ctx, st), "Potentially relevant reply was filtered out");
    LocalClusterState reply{};
    (void)simulate_ply2_opponent_turn(ctx, st, reply);
    check(reply.enemies[0].tile_idx != ctx.tile_map.find(farther), "Forecast used an unaffordable stop");
    // Hidden outsiders do not contribute a fresh isolation reading.
    auto hidden = b;
    vis[29] = 0;
    hidden.tiles[29].terrain_id = 1;
    b.tiles[29].terrain_id = 1;
    hidden.tiles[29].unit = make_unit(hidden, defs, 4, 100);
    hidden.tiles[29].unit->equipment = OrdnanceId::copper_sheathing;
    hidden.tiles[29].unit->turns_isolated = 4;
    check(project(b).initial_state == project(hidden).initial_state, "Hidden ship influenced the projected reset");
    finish_country_turn(later, defs, 1, tb.battle_rng);
    check(later.tiles[source].unit->turns_isolated == 3, "Unavailable supply must settle at turn end");
    begin_country_turn(later, defs, 1, tb.battle.round + 1);
    check(later.tiles[source].unit->movement == 1, "A later observation must reflect the new isolation");
}

// A short, fully observed corridor. Both projections of the same actor must
// accept exactly the vacant stops authorized by live movement.
void test_local_movement_costs(const CombatDefinitions& base) {
    using namespace oep_detail;
    if (!CandidateDecision::built) return;
    constexpr int huge = std::numeric_limits<int>::max();
    struct Case {
        int definition, allowance, basic, first, second, installation;
        bool reaches_second;
    };
    constexpr Case cases[]{
        {0, 4, huge, 2, 2, -1, false}, {0, 4, huge, 2, 2, 0, false},
        {0, 1, 0, 2, 2, -1, true}, {2, 2, 2, 2, 0, -1, true},
        {2, 2, 2, 3, 0, -1, false}, {2, 18, 2, 16, 2, -1, true},
        {2, 18, 2, 17, 2, -1, false}, {2, 6, 2, 2, 2, -1, true},
    };
    int mismatches = 0;
    for (const auto& c : cases) {
        auto defs = base;
        defs.terrain_movement[0] = c.basic;
        defs.armies[c.definition].movement = c.allowance;
        auto tb = make_board(9, 5, true);
        auto& b = tb.pos;
        for (int i = 0; i < 45; ++i) if (i < 12 || i > 15) b.tiles[i].terrain_id = 1;
        b.tiles[12].unit = make_unit(b, defs, c.definition, 100);
        b.tiles[15].unit = make_unit(b, defs, 0, 100);
        b.tiles[13].movement_cost = c.first;
        b.tiles[14].movement_cost = c.second;
        if (c.installation >= 0) b.tiles[13].installation = c.installation;
        const std::vector<std::uint8_t> vis(b.tiles.size(), 1);
        const auto live = query_movement(b, defs, 12, {0, true, -1, vis});
        check(live.destinations == (c.reaches_second ? std::vector<int>{13, 14} : std::vector<int>{13}),
              "Cost fixture disagrees with the movement contract");
        for (int dst : {13, 14}) {
            auto actual = tb;
            const auto moved = execute_movement(actual.pos, defs, 0, 12, dst, actual.battle,
                                                actual.battle_rng, actual.platform_rng);
            check((moved.status == MovementStatus::applied) == (dst == 13 || c.reaches_second),
                  "Movement query disagrees with settlement");
        }
        for (int observer : {0, 1}) {
            const CandidateDecision enabled(observer, true);
            const auto scan = scan_board_tactically(b, defs, observer, tb.bounds, vis, nullptr);
            const auto tiers = classify_unit_tiers_with_scan(b, defs, observer, tb.bounds, nullptr, vis, scan);
            ClusterContext ctx{};
            check(build_cluster_context(b, defs, observer, tb.bounds, nullptr, vis, scan, tiers,
                                        observer ? 15 : 12, false, {}, ctx) && ctx.theater_rollout &&
                      ctx.initial_state.friendly_count == 1 && ctx.initial_state.enemy_count == 1,
                  "Both observers must project the same corridor");
            const auto& st = ctx.initial_state;
            std::array<std::int8_t, kMaxClusterTiles> vacant{};
            const auto& unit = observer ? st.enemies[0] : st.friendlies[0];
            const int n = sim_reachable_vacant_tiles(ctx, st, unit, observer ? 2 : 1, vacant);
            std::vector<int> stops;
            for (int i = 0; i < n; ++i) stops.push_back(st.tiles[vacant[i]].world_tile);
            std::sort(stops.begin(), stops.end());
            if (stops != live.destinations) {
                ++mismatches;
                std::cerr << "Projected cost mismatch for side " << observer << ", basic " << c.basic
                          << ", first " << c.first << ", second " << c.second
                          << ", installation " << c.installation << '\n';
            }
        }
    }
    check(!mismatches, "Tactical and authoritative movement disagree on payable cost");
}

void test_passage(const CombatDefinitions& defs) {
    using namespace oep_detail;
    using enum DiplomaticStatus;
    const CandidateDecision active(0, true);
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    b.countries[2].relationship_group = 3;
    b.tiles[12].unit = make_unit(b, defs, 0, 100);
    b.tiles[23].unit = make_unit(b, defs, 0, 100);
    auto& city = b.tiles[22];
    city.construction = ConstructionSnapshot{0, 1, -1, false, 0, 0, 100, 100};
    const auto cluster = [&](bool hidden = false) {
        auto vis = compute_theater_visibility(b, defs, 0);
        if (hidden) vis[22] = 0;
        auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
        auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, 12, false, {}, ctx) &&
              ctx.initial_state.enemy_count == 1 && ctx.tile_map.find(22) >= 0, "Expected shared landing");
        return ctx;
    };
    for (auto relation : {military_access, allied, war, neutral, truce}) {
        change_territory_owner(b, 22, 2);
        b.diplomacy[{0, 2}].status = relation;
        for (auto other : {war, military_access, neutral}) {
            b.diplomacy[{1, 2}].status = other;
            const auto ctx = cluster();
            const auto dst = ctx.tile_map.find(22);
            for (int c : {0, 1}) {
                auto actual = tb;
                const auto move = execute_movement(actual.pos, defs, c, c ? 23 : 12, 22, actual.battle,
                                                   actual.battle_rng, actual.platform_rng);
                const bool allowed = move.status == MovementStatus::applied;
                const auto side = static_cast<std::int8_t>(c + 1);
                auto st = ctx.initial_state;
                const auto& unit = c ? st.enemies[0] : st.friendlies[0];
                const auto start = unit.tile_idx;
                std::array<std::int8_t, kMaxClusterTiles> out{};
                const int n = sim_reachable_vacant_tiles(ctx, st, unit, side, out);
                check((std::find(out.begin(), out.begin() + n, dst) != out.begin() + n) == allowed &&
                      sim_execute_move(ctx, st, side, 0, dst) == allowed, "Diplomatic entry disagrees with settlement");
                const auto& landing = st.tiles[dst];
                const auto owner = actual.pos.tiles[22].country;
                const int expected = owner == 0 ? 1 : owner == 1 || relation == war ? 2 : relation == allied ? 3 : 0;
                check(landing.owner_side == expected && landing.occupant_side == (allowed ? side : 0) &&
                      unit.tile_idx == (allowed ? dst : start), "Passage must not transfer the host city");
            }
        }
    }
    b.diplomacy[{0, 2}].status = military_access;
    city.industry_disrupted = true;
    const auto blocked = cluster();
    const auto unseen = cluster(true);
    check(!blocked.initial_state.tiles[blocked.tile_map.find(22)].supply_value &&
          unseen.initial_state.tiles[unseen.tile_map.find(22)].supply_value == 10,
          "A disruption can block visible recovery without revealing it through fog");
    city.industry_disrupted = false;
    city.construction->durability = 10;
    city.fire = 2;
    const auto hidden = cluster(true);
    const auto& masked = hidden.initial_state.tiles[hidden.tile_map.find(22)];
    check(masked.supply_value == 10 && masked.construction_durability == 100 && !masked.fire,
          "Military access cannot reveal hidden supply, wear or fire");
    const auto observed = cluster();
    const auto& seen = observed.initial_state.tiles[observed.tile_map.find(22)];
    check(!seen.supply_value && seen.construction_durability == 10 && seen.fire == 2, "Visible damage matters");
    city.unit = make_unit(b, defs, 0, 100);
    const auto occupied = cluster();
    auto st = occupied.initial_state;
    check(!sim_execute_move(occupied, st, 1, 0, occupied.tile_map.find(22)), "Cannot land on a visible host unit");
    city.unit.reset();
    // A visible enemy starts as a guest. It has its own transit treaty
    // with the landing host. Its starting host is at war with that host.
    b.countries[3].relationship_group = 4;
    b.diplomacy[{1, 3}].status = military_access;
    b.diplomacy[{2, 3}].status = war;
    b.diplomacy[{1, 2}].status = military_access;
    change_territory_owner(b, 23, 3);
    set_guest_country(b, 23, 1);
    const auto guest = cluster();
    st = guest.initial_state;
    const auto landing = guest.tile_map.find(22);
    check(sim_execute_move(guest, st, 2, 0, landing) && st.tiles[landing].owner_side == 0 &&
          st.tiles[landing].force != st.tiles[landing].host, "Enemy guest must use its own transit rights");
    change_territory_owner(b, 22, std::nullopt);
    const auto free = cluster();
    st = free.initial_state;
    const auto dst = free.tile_map.find(22);
    check(sim_execute_move(free, st, 1, 0, dst) && st.tiles[dst].owner_side == 1,
          "Unowned ground remains claimable");
    const auto home = free.tile_map.find(12);
    check(sim_execute_move(free, st, 1, 0, home) && sim_execute_move(free, st, 2, 0, dst) &&
          st.tiles[dst].owner_side == 2 && st.tiles[dst].host == st.tiles[dst].force,
          "A later move must use the new owner");
}

void test_station_settlement(const CombatDefinitions& defs) {
    using namespace oep_detail;
    using enum DiplomaticStatus;
    const CandidateDecision active(0, true);
    // One service point, no workshop money, no veteran, commander or adjacent heal.
    // Hold site quality fixed and vary admissibility of the station component.
    for (int host : {0, 1, 2, -1}) {
        auto original = make_board(9, 5, true);
        auto& b = original.pos;
        b.countries[0].resources.industry = 0;
        b.countries[2].relationship_group = 3;
        b.diplomacy[{0, 2}].status = military_access;
        b.diplomacy[{1, 2}].status = neutral;
        b.tiles[12].unit = make_unit(b, defs, 0, 25);
        b.tiles[23].unit = make_unit(b, defs, 0, 100);
        change_territory_owner(b, 22, host < 0 ? std::nullopt : std::optional<int>{host});
        b.tiles[22].construction = ConstructionSnapshot{0, 1, -1, false, 0, 0, 100, 100};
        b.tiles[22].industry_disrupted = false;
        const auto vis = compute_theater_visibility(b, defs, 0);
        const auto scan = scan_board_tactically(b, defs, 0, original.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, original.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, original.bounds, nullptr, vis, scan, tiers, 12, false, {}, ctx),
              "Wounded mover must have a local context");
        auto& st = ctx.initial_state;
        const auto start = ctx.tile_map.find(12), post = ctx.tile_map.find(22);
        check(st.friendly_count == 1 && start >= 0 && post >= 0 && st.tiles[post].supply_value == 10,
              "Expected observed station at the destination");
        const auto pristine = st;
        // Price a legal move as a test input. Never ask the policy to prefer it.
        ctx.actions[0][0] = {OepActionKind::move_only, post};
        OepGenome move{};
        LocalClusterState end{};
        auto moved = original;
        check(execute_movement(moved.pos, defs, 0, 12, 22, moved.battle,
                               moved.battle_rng, moved.platform_rng).status == MovementStatus::applied,
              "Station move must actually settle");
        const bool transfer = host == 1 || host < 0;
        check(moved.pos.tiles[22].industry_disrupted == transfer &&
              moved.pos.tiles[22].country == (host == 2 ? 2 : 0), "Host or interruption mismatch");
        for (int flags = 0; flags < 32; ++flags) {
            auto actual = moved;
            auto& nation = actual.pos.countries.at(0);
            auto& u = actual.pos.tiles[22].unit.value();
            nation.morale_pressure = (flags & 1) ? 2 : 0;
            u.attack_blocked = (flags & 2) != 0;
            u.fort_cooldown = (flags & 4) ? 1 : 0;
            u.recovery_requested = (flags & 8) != 0;
            u.turns_isolated = (flags & 16) ? 3 : 0;
            st = pristine;
            st.friendlies[0] = make_sim_unit(actual.pos, defs, 12, start, u, 0, true, false, true);
            st.friendlies[0].movement = pristine.friendlies[0].movement;
            const auto price = simulate_ply1_genome(ctx, move, end).score;
            check(end.friendlies[0].tile_idx == post, "Station probe did not move");
            const auto quoted = projected_station_recovery(ctx, end.friendlies[0], end.tiles[post]);
            check(end.friendlies[0].strength == 25, "A prediction spent recovery");
            st.tiles[post].supply_value = 0;
            const auto empty = simulate_ply1_genome(ctx, move, end).score;
            finish_country_turn(actual.pos, defs, 0, actual.battle_rng);
            const auto& after = actual.pos.tiles[22].unit.value();
            const int expected = !transfer && !(flags & 1) && (!(flags & 6) || (flags & 8)) ? 10 : 0;
            check(after.strength == 25 + expected && quoted == expected,
                  "Station quote disagrees with authoritative support and rest");
            check(expected ? price > empty : price == empty, "Lost a legitimate quote or priced unavailable rest");
            if (!transfer) check(!after.turns_isolated, "A working hub refreshes supply before the rest check");
        }
    }
    // A locked actor is different from someone who submitted a wait.
    // A later occupant cannot turn an interrupted site into an intact one.
    ClusterContext ctx{};
    ctx.initial_state.tile_count = 1;
    auto& site = ctx.initial_state.tiles[0];
    site.supply_value = 10;
    site.host = 2;
    site.transfer_disrupts = true;
    SimUnit unit{};
    unit.tile_idx = 0;
    unit.strength = 98;
    unit.attack_blocked = true;
    check(projected_station_recovery(ctx, unit, site) == 2, "Preserve legacy evaluation outside theater");
    ctx.theater_rollout = true;
    check(!projected_station_recovery(ctx, unit, site), "Ordinary attack has already spent rest");
    unit.recovery_requested = true;
    check(projected_station_recovery(ctx, unit, site) == 2, "Rest request or deficit cap lost");
    auto visited = site;
    visited.host = 1;
    check(!projected_station_recovery(ctx, unit, visited), "Following formation used an interrupted facility");
    visited.transfer_disrupts = false;
    check(projected_station_recovery(ctx, unit, visited) == 2, "Site without disruption was closed");
    unit.alive = false;
    unit.tile_idx = -1;
    check(!projected_station_recovery(ctx, unit, visited), "Removed unit received a quote");
}

void test_guest_station_score(const CombatDefinitions& defs) {
    using namespace oep_detail;
    using enum DiplomaticStatus;
    const CandidateDecision active(0, true);
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    b.countries[2].relationship_group = 3;
    b.diplomacy[{0, 1}].status = war;
    b.diplomacy[{1, 2}].status = neutral;
    b.tiles[23].unit = make_unit(b, defs, 0, 100);
    change_territory_owner(b, 12, 2);
    auto& post = b.tiles[12];
    post.unit = make_unit(b, defs, 0, 100);
    post.unit->strength = 25;
    post.construction = ConstructionSnapshot{0, 1, -1, false, 0, 0, 100, 100};
    set_guest_country(b, 12, 0);
    FrontOrder order;
    order.mission = FrontMission::regroup;
    order.target = 11;
    for (auto relation : {military_access, allied, neutral, truce, war}) {
        b.diplomacy[{0, 2}].status = relation;
        for (bool disrupted : {false, true}) {
            post.industry_disrupted = disrupted;
            const auto vis = compute_theater_visibility(b, defs, 0);
            const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
            const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, &order, vis, scan);
            ClusterContext ctx{};
            check(build_cluster_context(b, defs, 0, tb.bounds, &order, vis, scan, tiers, 12, false, {}, ctx),
                  "Expected guest in tactical context");
            auto& st = ctx.initial_state;
            check(st.friendly_count == 1 && vulnerable_corps(st.friendlies[0]) && preserving_force(ctx) &&
                  ctx.actions[0][0].kind == OepActionKind::wait, "Expected wounded guest with a hold option");
            // Measure just the marginal value of station supply. No chosen move or score is prescribed.
            LocalClusterState out{};
            OepGenome hold{};
            const int value = simulate_ply1_genome(ctx, hold, out).score;
            st.tiles[ctx.tile_map.find(12)].supply_value = 0;
            const int empty = simulate_ply1_genome(ctx, hold, out).score;
            const bool supplied = !disrupted && countries_can_pass(b, 0, 2);
            check(supplied ? value > empty : value == empty, "Regroup scored unavailable guest supply");
        }
    }
}

void test_omitted_visible_foe(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto tb = make_board(9, 5, true);
    auto& b = tb.pos;
    change_territory_owner(b, 21, 1);
    b.tiles[12].unit = make_unit(b, defs, 0, 100);
    b.tiles[12].unit->base_morale = -2;
    b.tiles[12].unit->morale = -2;
    b.tiles[21].unit = make_unit(b, defs, 0, 100);
    b.tiles[23].unit = make_unit(b, defs, 0, 100);
    auto vis = compute_theater_visibility(b, defs, 0);
    check(vis[21] && vis[22] && vis[23], "Landing and both opposing units must be visible");
    auto actual = tb;
    const auto result = execute_movement(actual.pos, defs, 0, 12, 22, actual.battle,
                                         actual.battle_rng, actual.platform_rng);
    check(result.status == MovementStatus::applied && actual.pos.tiles[22].unit->morale == -3,
          "Settled reference must be an opposed landing");
    const auto simulate = [&](int seat, int cap, bool remove_active = false) {
        auto config = defs;
        config.ai_ablation.operator_trial.seat = seat;
        config.ai_ablation.operator_trial.retain_static_foes = seat >= 0;
        auto scan = scan_board_tactically(b, config, 0, tb.bounds, vis, nullptr);
        auto tiers = classify_unit_tiers_with_scan(b, config, 0, tb.bounds, nullptr, vis, scan);
        OepClusterConfig limits{};
        limits.max_cluster_enemies = cap;
        ClusterContext ctx{};
        check(build_cluster_context(b, config, 0, tb.bounds, nullptr, vis, scan, tiers, 12, false, limits, ctx),
              "Expected a local cluster");
        auto st = ctx.initial_state;
        const auto other = ctx.tile_map.find(23);
        const auto first = ctx.tile_map.find(21);
        const auto landing = ctx.tile_map.find(22);
        check(first >= 0 && other >= 0 && landing >= 0 && st.enemy_count == cap, "No additional actor slots");
        if (CandidateDecision::active(0) && cap == 1 && seat < 0) {
            auto copy = st;
            const auto& t = st.tiles[other];
            check(t.occupant_slot == -1 && !t.hostile_occupant() &&
                  sim_execute_move(ctx, copy, 1, 0, other) == !vis[23],
                  "Actor cap cannot erase visible occupancy or reveal hidden occupancy");
            std::array<std::int8_t, kMaxClusterTiles> out{};
            const int n = sim_reachable_vacant_tiles(ctx, st, st.friendlies[0], 1, out);
            check((std::find(out.begin(), out.begin() + n, other) != out.begin() + n) == !vis[23],
                  "Reachable landings must respect overflow occupancy");
        }
        if (cap == 1 && seat == 0 && vis[23]) {
            const auto& t = st.tiles[other];
            check(t.occupant_side == SimTile::static_foe && t.occupant_slot == -1,
                  "A visible omitted unit occupies its tile without becoming an actor");
            auto copy = st;
            check(!sim_execute_move(ctx, copy, 1, 0, other), "A static enemy blocks a simulated landing");
        }
        if (remove_active) {
            check(st.tiles[first].occupant_side == 2, "Expected first foe in the dynamic slot");
            st.enemies[st.tiles[first].occupant_slot].alive = false;
            st.tiles[first].occupant_side = 0;
            st.tiles[first].occupant_slot = -1;
        }
        check(sim_execute_move(ctx, st, 1, 0, landing), "Expected empty landing");
        return st.friendlies[0].morale;
    };
    check(simulate(-1, 1) == -2 && simulate(1, 1) == -2 && simulate(-1, 2) == -3,
          "Reproduce the actor cap discontinuity and isolate the trial seat");
    check(simulate(0, 1) == -3 && simulate(0, 2) == -3 && simulate(0, 1, true) == -2,
          "Correct opposition without retaining a removed unit");
    if (CandidateDecision::built) {
        const CandidateDecision active(0, true);
        check(simulate(-1, 1) == -2, "Occupancy alone adds no pincer");
        vis[23] = 0;
        check(simulate(-1, 1) == -2, "Hidden blockade must not affect morale");
    }
    vis[23] = 0;
    check(simulate(0, 1) == -2, "An unseen foe cannot create a simulated pincer");
    b.tiles[23].unit.reset();
    check(simulate(0, 1) == -2, "Hidden occupancy must not affect the prediction");
    if (CandidateDecision::built) {
        const CandidateDecision active(0, true);
        for (int k = 0; k < b.grid.tile_count(); ++k) {
            if (k == 12 || k == 21) continue;
            change_territory_owner(b, k, 0);
            b.tiles[k].unit = make_unit(b, defs, 0, 100);
            b.tiles[k].unit->movement = 0;
            b.tiles[k].unit->attack_blocked = true;
            b.tiles[k].unit->commander = CommanderSnapshot{42, {}, 0, {50, -1}};
        }
        vis = compute_theater_visibility(b, defs, 0);
        auto cfg = defs;
        cfg.commanders[42] = {{-1, -1, -1, -1}};
        cfg.items[50] = {14, 6, -1};
        for (bool relations : {true, false}) {
            if (!relations) b.diplomacy.clear();
            const auto scan = scan_board_tactically(b, cfg, 0, tb.bounds, vis, nullptr);
            const auto tiers = classify_unit_tiers_with_scan(b, cfg, 0, tb.bounds, nullptr, vis, scan);
            ClusterContext ctx{};
            check(build_cluster_context(b, cfg, 0, tb.bounds, nullptr, vis, scan, tiers, 12, false, {}, ctx),
                  "Dense friendly cluster");
            const auto& st = ctx.initial_state;
            check(st.static_ally_count == kMaxClusterStaticAllies && st.tile_count > st.static_ally_count + 2,
                  "Exercise overflow beyond the support slots");
            for (int k = 0; k < st.tile_count; ++k)
                check(st.tiles[k].occupant_side != 0, "A visible friendly cannot disappear at the support cap");
            for (int k = 0; k < st.tile_count; ++k) {
                const auto& tile = st.tiles[k];
                if (tile.world_tile == 12 || tile.world_tile == 21) continue;
                check(ctx.support.by_origin[k].attack == 6 && (ctx.support.by_origin[k].recipients & 1u) &&
                      (ctx.passage.rights[tile.force].transit & 1u), "Keep support and transit past the actor cap");
            }
        }
    }
}

void test_completed_horizon_retention(const CombatDefinitions& defs) {
    const CandidateDecision active(0, true);
    auto tb = make_board(10, 6, true);
    auto& b = tb.pos;
    for (int y = 0; y < 6; ++y) {
        b.tiles[idx(10, 4, y)].unit = make_unit(b, defs, y % 3, 35 + 9 * y);
        b.tiles[idx(10, 5, y)].unit = make_unit(b, defs, (y + 2) % 4, 91 - 6 * y);
    }
    const auto lead = first_ai_unit(b, 0);
    check(lead.has_value(), "Expected a contested front");
    for (int round = 1; round <= 8; ++round) {
        tb.battle.round = round;
        OepClusterDiagnostics diag{};
        const auto plan = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag);
        check(plan && diag.ran_oep && diag.cluster_friendly_count > 3 && diag.total_ply2_evals > 0,
              "Expected competing full-horizon plans");
        check(diag.total_ply1_evals <= 52 && diag.ply1_replays <= 6 &&
                  diag.total_ply2_evals <= 7 && diag.total_ply3_evals <= 7,
              "Retention must not add evaluations");
        if (diag.selected_rank != std::max(diag.earlier_rank, diag.finalist_rank))
            throw std::runtime_error("Lost completed evaluation in round " + std::to_string(round) +
                " earlier=" + std::to_string(diag.earlier_rank) + " finalist=" + std::to_string(diag.finalist_rank));
    }
}

void test_rebuild_local_view(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto tb = make_board(8, 5, true);
    auto& b = tb.pos;
    b.tiles[19].unit = make_unit(b, defs, 0, 100);
    b.tiles[20].unit = make_unit(b, defs, 0, 100);
    auto assemble = [&](ClusterContext& ctx, const CombatDefinitions& rules, int who,
                        int anchor, const FrontOrder* order) {
        const CandidateDecision decision(who, true);
        const auto vis = compute_theater_visibility(b, rules, who);
        const auto scan = scan_board_tactically(b, rules, who, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, rules, who, tb.bounds, order, vis, scan);
        return build_cluster_context(b, rules, who, tb.bounds, order, vis, scan, tiers, anchor, true, {}, ctx);
    };
    ClusterContext reused{}, fresh{};
    FrontOrder order{};
    order.mission = FrontMission::regroup;
    order.target = 19;
    check(assemble(reused, defs, 0, 19, &order) && reused.rally_tile == 19 &&
          reused.tile_map.find(20) >= 0, "Build a directed first view");
    check(!assemble(reused, defs, 0, -1, &order) && reused.tile_map.find(20) < 0,
          "A failed build cannot leave a usable index from another call");
    auto second = defs;
    second.installation_penalties.erase(0);
    tb.bounds.right = 5;
    check(assemble(reused, second, 1, 20, nullptr) && assemble(fresh, second, 1, 20, nullptr),
          "Build the other perspective after a failed build");
    check(reused.country == 1 && reused.rally_tile < 0 && reused.mission_weight == 0 &&
          reused.inst_pen_table == fresh.inst_pen_table &&
          reused.initial_state.tile_count == fresh.initial_state.tile_count &&
          reused.legal_vacant_world_landings == fresh.legal_vacant_world_landings &&
          reused.action_counts == fresh.action_counts && reused.blitz_counts == fresh.blitz_counts,
          "Do not reuse goals, omitted rule fields or legal actions from the first view");
    for (int w = 0; w < b.grid.tile_count(); ++w)
        check(reused.tile_map.find(w) == fresh.tile_map.find(w), "Rebuild every local index");
    for (int slot = 0; slot < fresh.initial_state.friendly_count; ++slot) {
        for (int k = 0; k < fresh.action_counts[slot]; ++k) {
            const auto& a = reused.actions[slot][k];
            const auto& ref = fresh.actions[slot][k];
            check(a.kind == ref.kind && a.landing_idx == ref.landing_idx && a.target_idx == ref.target_idx &&
                  a.prior_score == ref.prior_score, "A fresh and a reused output must agree on the portfolio");
        }
    }
}

void test_local_arrival(const CombatDefinitions& defs) {
    using namespace oep_detail;
    using enum DiplomaticStatus;
    constexpr int src = 18, land = 19, target = 20, neighbor = 21;
    constexpr int helper = 9, blocker = 10;
    const CandidateDecision decision(0, true);
    for (int sample = 0; sample < 5; ++sample) {
        auto tb = make_board(8, 5, true);
        auto& b = tb.pos;
        b.countries[2].relationship_group = 3;
        b.diplomacy[{0, 2}].status = sample >= 3 ? war : neutral;
        b.diplomacy[{1, 2}].status = sample == 1 || sample == 2 ? war : neutral;
        b.tiles[src].unit = make_unit(b, defs, 0, 100);
        b.tiles[target].unit = make_unit(b, defs, 0, 100);
        change_territory_owner(b, neighbor, 2);
        b.tiles[neighbor].unit = make_unit(b, defs, 0, 100);
        if (sample == 2) b.tiles[target].unit->base_morale = b.tiles[target].unit->morale = -2;
        if (sample >= 3) {
            b.tiles[src].unit->base_morale = b.tiles[src].unit->morale = -2;
            for (int d : {1, 4}) {
                const int t = b.grid.neighbors(land)[d];
                change_territory_owner(b, t, 2);
                b.tiles[t].unit = make_unit(b, defs, 0, sample == 4 && t == blocker ? 1 : 100);
            }
        }
        if (sample == 4) b.tiles[helper].unit = make_unit(b, defs, 0, 100);
        const std::vector<std::uint8_t> seen(b.tiles.size(), 1);
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, seen, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, seen, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, seen, scan, tiers, src, true, {}, ctx),
              "Expected a local exchange");
        const auto& root = ctx.initial_state;
        const auto k = ctx.tile_map.find(land), t = ctx.tile_map.find(target);
        const auto start = ctx.tile_map.find(src);
        check(k >= 0 && t >= 0 && start >= 0 && root.friendlies[0].tile_idx == start, "Test endpoints");
        OepAction request{};
        request.kind = OepActionKind::move_attack;
        request.landing_idx = k;
        request.target_idx = t;
        const bool extracted = action_to_live_plan(ctx, b, defs, 0, seen, 0, request).has_value();
        int count = 0, prior = -1;
        for (int i = 0; i < ctx.action_counts[0]; ++i) {
            const auto& a = ctx.actions[0][i];
            if (a.kind == request.kind && a.landing_idx == k && a.target_idx == t) {
                ++count;
                prior = a.prior_score;
            }
        }
        LandingPreview preview(ctx, root, 1, 0);
        const auto initial = preview.forecast(k, t);
        check(preview.can_attack_from(start) && preview.can_attack_from(k) == initial.has_value(),
              "A blocked landing cannot contaminate a different query");
        check(extracted == (sample < 3) && initial.has_value() == extracted,
              "Submit only a currently executable move and follow-up");
        check(root.friendlies[0].tile_idx == start && !root.tiles[k].occupant_side, "Read-only preview");
        auto moved = root;
        if (sample == 4) {
            const auto other = ctx.tile_map.find(helper), victim = ctx.tile_map.find(blocker);
            check(other >= 0 && victim >= 0 && root.tiles[other].occupant_side == 1, "Peer available");
            check(count == 1 && preview.forecast(k, t, true).has_value(),
                  "Keep the conditional opportunity in the actual portfolio");
            const auto setup = sim_execute_attack(ctx, moved, 1, root.tiles[other].occupant_slot, victim);
            const auto paid = execute_attack(b, defs, {0, helper, blocker}, tb.battle, tb.hq,
                                             tb.battle_rng, tb.platform_rng);
            check(setup.defender_died && paid.status == AttackStatus::applied && !b.tiles[blocker].unit,
                  "A peer can remove pressure before the mover acts");
        }
        const auto expected = LandingPreview(ctx, moved, 1, 0).forecast(k, t);
        check(sim_execute_move(ctx, moved, 1, 0, k), "Project an available landing");
        const auto local = sim_execute_attack(ctx, moved, 1, 0, t);
        const auto step = execute_movement(b, defs, 0, src, land, tb.battle, tb.battle_rng, tb.platform_rng);
        check(step.status == MovementStatus::applied, "Execute the same legal move");
        const auto targets = attack_targets(b, defs, land);
        const bool legal = std::find(targets.begin(), targets.end(), target) != targets.end();
        check(legal == (sample != 3) && local.executed == legal && expected.has_value() == legal,
              "Eligibility after the actual move");
        if (!legal) {
            check(count == 0 && b.tiles[land].unit->morale == -3, "No slot for an impossible continuation");
            continue;
        }
        const auto exchange = resolve_damage_exchange(b, defs, land, target);
        BattleRandom random(11);
        const auto paid = calculate_damage(exchange, random);
        check(expected->dealt == paid.damage_to_defender && expected->taken == paid.damage_to_attacker &&
              local.dealt == expected->dealt && local.taken == expected->taken,
              "Predict the arrival, including the right to respond");
        if (sample < 3) {
            const int score = static_cast<int>(paid.damage_to_defender * 1.4f) -
                              static_cast<int>(paid.damage_to_attacker * 1.15f) +
                              (has_opposed_enemies(b, target) ? 22 : 0);
            check(count == 1 && prior == score, "Unchanged prior formula reads the arrived state");
        }
    }
}

void test_local_affiliations(const CombatDefinitions& defs) {
    using namespace oep_detail;
    using enum DiplomaticStatus;
    const CandidateDecision active(0, true);
    constexpr int left = 19, center = 20, right = 21, branch = 12;
    ClusterContext ctx{};
    auto project = [&](const TestBoard& tb, bool hide = false) {
        const auto& b = tb.pos;
        auto vis = compute_theater_visibility(b, defs, 0);
        vis[right] = hide ? 0 : 1;
        vis[branch] = 1;
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, left, true, {}, ctx),
              "Three-country local projection");
        check(ctx.theater_rollout && ctx.passage.theater_diplomacy &&
              ctx.tile_map.find(left) >= 0 && ctx.tile_map.find(center) >= 0 &&
              (ctx.tile_map.find(right) < 0) == (tb.bounds.right == 5), "Local and external neighbor");
    };
    auto initial = [&]() {
        auto tb = make_board(8, 5, true);
        auto& b = tb.pos;
        b.countries[2].relationship_group = 3;
        b.tiles[left].unit = make_unit(b, defs, 0, 100);
        b.tiles[center].unit = make_unit(b, defs, 0, 100);
        change_territory_owner(b, right, 2);
        return tb;
    };
    auto exchange_matches = [&](const TestBoard& tb) {
        const auto& s = ctx.initial_state;
        const auto from = ctx.tile_map.find(left), to = ctx.tile_map.find(center);
        const auto& us = s.friendlies[s.tiles[from].occupant_slot];
        const auto& them = s.enemies[s.tiles[to].occupant_slot];
        const auto predicted = std::pair{
            sim_expected_one_way_damage(ctx, s, from, to, us, them, 1, 2, false),
            sim_expected_one_way_damage(ctx, s, to, from, them, us, 2, 1, true)};
        const auto exchange = resolve_damage_exchange(tb.pos, defs, left, center);
        BattleRandom random(11);
        const auto paid = calculate_damage(exchange, random);
        check(predicted == std::pair{paid.damage_to_defender, paid.damage_to_attacker},
              "Compare both fixed outcomes against the authoritative exchange");
    };
    for (int bound : {8, 5}) {
        for (auto ours : {war, allied, neutral, military_access, truce}) {
            for (auto other : {war, allied, neutral, military_access, truce}) {
                auto tb = initial();
                tb.bounds.right = bound;
                auto& b = tb.pos;
                b.diplomacy[{0, 2}].status = ours;
                b.diplomacy[{1, 2}].status = other;
                for (int t : {center, branch, right}) b.tiles[t].installation = 0;
                project(tb);
                const auto actual = is_connected_trench_line(b, center);
                check(actual == (other == allied) &&
                      sim_is_connected_trench(ctx, ctx.initial_state, ctx.tile_map.find(center)) == actual,
                      "Adjacent ownership is relative to the center");
                exchange_matches(tb);
                if (ours != allied) {
                    project(tb, true);
                    check(!sim_is_connected_trench(ctx, ctx.initial_state, ctx.tile_map.find(center)),
                          "A hidden neighbor of the defender does not complete a line");
                }
                b.tiles[center].installation.reset();
                b.tiles[right].unit = make_unit(b, defs, 0, 100);
                project(tb);
                const auto k = ctx.tile_map.find(center);
                auto s = ctx.initial_state;
                sim_update_unit_morale_at(ctx, s, k);
                const auto opposed = has_opposed_enemies(b, center);
                check(opposed == (other == war) &&
                      s.enemies[s.tiles[k].occupant_slot].morale_situation == static_cast<int>(opposed),
                      "Count actual opponents of the defender, including a third party");
                check(sim_flank_support(ctx, s, k, ctx.tile_map.find(left), -1, 2) == opposed,
                      "A third party cannot supply pressure when at peace with the defender");
                if (ours != allied) {
                    project(tb, true);
                    check(!sim_has_opposed_enemies(ctx, ctx.initial_state, ctx.tile_map.find(center), 2),
                          "A hidden unit cannot affect morale after rebuilding the same context");
                }
            }
        }
    }
    auto guests = initial();
    auto& g = guests.pos;
    g.diplomacy[{0, 2}].status = allied;
    g.diplomacy[{1, 2}].status = military_access;
    for (int t : {left, center}) {
        change_territory_owner(g, t, 2);
        set_guest_country(g, t, t == left ? 0 : 1);
        g.tiles[t].installation = 0;
    }
    project(guests);
    exchange_matches(guests);
    // The owner of an empty location changes to the moving country. The
    // boundary contact remains static. Old alliances cannot survive capture.
    for (int bound : {8, 5}) {
        auto tb = initial();
        tb.bounds.right = bound;
        auto& b = tb.pos;
        b.diplomacy[{0, 2}].status = war;
        b.diplomacy[{1, 2}].status = allied;
        b.tiles[center].unit.reset();
        b.tiles[branch].unit = make_unit(b, defs, 0, 100);
        b.tiles[right].unit = make_unit(b, defs, 0, 100);
        for (int t : {center, branch, right}) b.tiles[t].installation = 0;
        project(tb);
        const auto k = ctx.tile_map.find(center);
        auto s = ctx.initial_state;
        check(is_connected_trench_line(b, center) && sim_is_connected_trench(ctx, s, k),
              "The original owner is linked to the external ally");
        const auto move = execute_movement(b, defs, 0, left, center, tb.battle, tb.battle_rng, tb.platform_rng);
        check(move.status == MovementStatus::applied && b.tiles[center].country == 0 &&
              sim_execute_move(ctx, s, 1, 0, k), "Execute the same capture");
        check(!is_connected_trench_line(b, center) && !sim_is_connected_trench(ctx, s, k),
              "A new owner needs its own links");
    }
}

void test_projected_support(const CombatDefinitions& base) {
    using namespace oep_detail;
    using enum DiplomaticStatus;
    auto defs = base;
    defs.commanders[42] = {{-1, -1, -1, -1}};
    defs.items[50] = {14, 6, -1};
    defs.items[51] = {15, 7, -1};
    auto tb = make_board(8, 5, true);
    auto& b = tb.pos;
    constexpr int start = 18, landing = 19, target = 20, support = 21;
    b.tiles[start].unit = make_unit(b, defs, 0, 100);
    b.tiles[target].unit = make_unit(b, defs, 0, 100);
    const CommanderSnapshot officer{42, {}, 0, {50, 51}};
    const TileRelocation move{start, landing, 0, true};
    auto live = [&] {
        const auto exchange = resolve_damage_exchange(b, defs, landing, target, &move);
        BattleRandom random(11);
        const auto paid = calculate_damage(exchange, random);
        return std::pair{paid.damage_to_defender, paid.damage_to_attacker};
    };
    auto predicted = [&](bool enabled, bool hidden = false) {
        const CandidateDecision active(0, enabled);
        auto vis = compute_theater_visibility(b, defs, 0);
        if (hidden) vis[support] = 0;
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, start, true, {}, ctx),
              "Build a move and adjacent exchange");
        const auto& st = ctx.initial_state;
        const auto from = ctx.tile_map.find(landing), to = ctx.tile_map.find(target);
        check(from >= 0 && to >= 0 && st.tiles[to].occupant_side == 2, "See target from landing");
        check((ctx.tile_map.find(support) < 0) == (tb.bounds.right == 5), "Check local and outer support");
        const auto& us = st.friendlies[0];
        const auto& them = st.enemies[st.tiles[to].occupant_slot];
        const auto forecast = std::pair{
            sim_expected_one_way_damage(ctx, st, from, to, us, them, 1, 2, false),
            sim_expected_one_way_damage(ctx, st, to, from, them, us, 2, 1, true)};
        if (enabled) {
            auto moved = st;
            check(sim_execute_move(ctx, moved, 1, 0, from), "Execute projected move");
            const auto result = sim_execute_attack(ctx, moved, 1, 0, to);
            // TileRelocation models a fixed morale preview. Actual movement
            // also updates pressure on arrival. Compare the two stages to
            // their respective authoritative consumers.
            auto actual = tb;
            if (hidden) actual.pos.tiles[support].unit.reset();
            const auto step = execute_movement(actual.pos, defs, 0, start, landing, actual.battle,
                                               actual.battle_rng, actual.platform_rng);
            check(step.status == MovementStatus::applied, "Execute the authoritative move");
            const auto after = resolve_damage_exchange(actual.pos, defs, landing, target);
            BattleRandom random(11);
            const auto paid = calculate_damage(after, random);
            const auto outcome = std::pair{paid.damage_to_defender, paid.damage_to_attacker};
            check(result.executed && outcome == std::pair{result.dealt, result.taken},
                  "A moving unit cannot grant itself attack or defense from its old tile");
            if (has_opposed_enemies(actual.pos, target)) {
                check(forecast == std::pair{50, 50} && outcome == std::pair{55, 45},
                      "Arrival actually changed pressure on the defender");
            } else {
                check(forecast == outcome, "Unchanged pressure preserves the preview");
            }
        }
        return forecast;
    };
    const auto alone = live();
    check(predicted(true) == alone, "Flat terrain fixed rolls");
    b.countries[2].relationship_group = 3;
    change_territory_owner(b, support, 2);
    b.tiles[support].unit = make_unit(b, defs, 0, 100);
    b.tiles[support].unit->commander = officer;
    for (int right : {8, 5}) {
        tb.bounds.right = right;
        b.diplomacy[{0, 2}].status = war;
        for (auto relation : {allied, war, neutral, military_access, truce}) {
            b.diplomacy[{1, 2}].status = relation;
            const auto expected = live();
            check((expected != alone) == (relation == allied), "Only an ally can support a defender");
            check(predicted(true) == expected, "Common enemies do not share equipment automatically");
        }
        b.diplomacy[{1, 2}].status = allied;
        check(predicted(true, true) == alone, "An unseen ally cannot affect the forecast");
        b.diplomacy[{0, 2}].status = neutral;
        check(predicted(true) == live(), "A visible neutral may be allied to the defender");
    }
    tb.bounds.right = 8;
    // A guest in the host country's space retains its own affiliations.
    change_territory_owner(b, support, 1);
    set_guest_country(b, support, 2);
    b.diplomacy[{1, 2}].status = military_access;
    check(live() == alone && predicted(true) == alone, "Access alone grants no bonus to the host");
    set_guest_country(b, support, std::nullopt);
    b.tiles[support].unit.reset();
    b.tiles[start].unit->commander = officer;
    check(live() == alone && predicted(false) != alone, "Expose historical self support");
    check(predicted(true) == alone, "No self support");
}

void test_spent_defender_survives_only_if_not_killed(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto tb = make_board(8, 5, true);
    auto& b = tb.pos;
    constexpr int lead = 18, screen = 19, opponent = 20;
    b.tiles[lead].unit = make_unit(b, defs, 0, 100);
    b.tiles[screen].unit = make_unit(b, defs, 0, 100);
    b.tiles[screen].unit->movement = 0;
    b.tiles[screen].unit->attack_blocked = true;
    b.tiles[opponent].unit = make_unit(b, defs, 0, 100);
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
    const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
    ClusterContext ctx{}, control{};
    auto build = [&](ClusterContext& local, bool enabled) {
        const CandidateDecision active(0, enabled);
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, lead, true, {}, local),
              "Build a local defense with an exhausted screen");
        auto& root = local.initial_state;
        check(root.friendly_count == 1 && root.spent_friendly_count == 1 && root.enemy_count == 1 &&
              local.actions[0][0].kind == OepActionKind::wait, "Only the lead can act");
        root.enemies[0].max_movement = 0;
    };
    LocalClusterState first{}, reply{};
    OepGenome hold{};
    auto expose_screen = [&](const ClusterContext& local) {
        simulate_ply1_genome(local, hold, first);
        // Isolate the screen as the only possible defender. No city can trigger the reply.
        first.tiles[first.friendlies[0].tile_idx].occupant_side = 0;
        first.friendlies[0].tile_idx = -1;
        first.friendlies[0].alive = false;
    };
    build(control, false);
    expose_screen(control);
    check(!ply2_has_active_threat(control, first) && first.spent_friendly_count == 1,
          "The disabled path still defers this unit to the next turn");
    build(ctx, true);
    expose_screen(ctx);
    check(ply2_has_active_threat(ctx, first), "Spent units cannot disappear during the opposing turn");
    check(first.friendly_count == 2 && first.spent_friendly_count == 0 &&
          first.friendlies[1].attack_blocked && !first.friendlies[1].movement &&
          first.enemies[0].strength == 100 && ctx.initial_state.friendly_count == 1,
          "Keep the screen passive and the root unchanged");
    simulate_ply2_opponent_turn(ctx, first, reply);
    check(reply.friendlies[1].alive && reply.friendlies[1].strength < 100 &&
          reply.enemies[0].strength < 100 && ply3_has_continuation_opportunity(ctx, reply),
          "The spent unit can take damage and counter before its next turn");
    ctx.initial_state.spent_friendlies[0].strength = 1;
    expose_screen(ctx);
    check(simulate_ply2_opponent_turn(ctx, first, reply) < 0 && !reply.friendlies[1].alive &&
          !ply3_has_continuation_opportunity(ctx, reply) && simulate_ply3_friendly_continuation(ctx, reply) == 0,
          "A killed screen must stay dead during the continuation");
    auto& root = ctx.initial_state;
    const auto tile = root.spent_friendlies[0].tile_idx;
    // A passive defender may also be hit before the opposing turn. Put the
    // enemy between the lead and screen for an area-effect attack.
    const auto enemy = root.enemies[0].tile_idx;
    const auto original = root;
    std::swap(root.tiles[tile].occupant_side, root.tiles[enemy].occupant_side);
    root.spent_friendlies[0].tile_idx = root.spent_friendlies[0].start_tile_idx = enemy;
    root.enemies[0].tile_idx = root.enemies[0].start_tile_idx = tile;
    root.friendlies[0].army_type = 13;
    ctx.action_counts[0] = 2;
    ctx.actions[0][1] = {OepActionKind::attack_only, root.friendlies[0].tile_idx, tile};
    OepGenome area{};
    area.action_idx[0] = 1;
    const auto hit = simulate_ply1_genome(ctx, area, first);
    check(hit.friendly_splash_pen > 0 && !first.friendlies[1].alive &&
          first.tiles[enemy].occupant_side == 0 && first.spent_friendly_count == 0,
          "Carry passive casualties into the reply without a second copy");
    root = original;
    root.tiles[tile].occupant_side = SimTile::bystander;
    simulate_ply1_genome(ctx, hold, first);
    check(first.friendly_count == 1 && first.tiles[tile].occupant_side == SimTile::bystander,
          "Keep untracked occupancy intact");
    root.tiles[tile].occupant_side = 3;
    for (int i = 1; i < kMaxClusterFriendly; ++i) root.friendlies[i].alive = false;
    root.friendly_count = kMaxClusterFriendly;
    simulate_ply1_genome(ctx, hold, first);
    check(first.friendly_count == kMaxClusterFriendly && first.tiles[tile].occupant_side == 3,
          "Do not displace a selected slot when the cluster is full");
}

void test_moving_flank_support(const CombatDefinitions& defs) {
    using namespace oep_detail;
    auto tb = make_board(8, 5, true);
    auto& b = tb.pos;
    constexpr int west = 18, center = 19, east = 20;
    change_territory_owner(b, west, 1);
    b.tiles[center].unit = make_unit(b, defs, 0, 100);
    b.tiles[west].unit = make_unit(b, defs, 2, 100);
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
    const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
    auto build = [&](ClusterContext& ctx, bool enabled) {
        const CandidateDecision active(0, enabled);
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, center, true, {}, ctx) &&
              ctx.initial_state.friendly_count == 1 && ctx.initial_state.enemy_count == 1,
              "Expected a lone opponent facing one defender");
    };
    ClusterContext ctx{};
    build(ctx, true);
    auto& st = ctx.initial_state;
    const auto w = ctx.tile_map.find(west), c = ctx.tile_map.find(center), e = ctx.tile_map.find(east);
    check(w >= 0 && c >= 0 && e >= 0 && st.tiles[c].nbr[0] == e && st.tiles[c].nbr[3] == w,
          "Expected opposing local neighbors");
    std::array<std::int8_t, kMaxClusterTiles> reach{};
    const int count = sim_reachable_vacant_tiles(ctx, st, st.enemies[0], 2, reach);
    check(std::find(reach.begin(), reach.begin() + count, e) != reach.begin() + count,
          "The cavalry can go round the defender");
    LocalClusterState reply{};
    simulate_ply2_opponent_turn(ctx, st, reply);
    check(reply.friendlies[0].strength < 100 && reply.enemies[0].tile_idx == w,
          "A mover counted its own departure as flank support");
    // The historical selector rewarded the apparent second attacker.
    ClusterContext control{};
    build(control, false);
    simulate_ply2_opponent_turn(control, control.initial_state, reply);
    check(reply.enemies[0].tile_idx == control.tile_map.find(east), "Changed the disabled selector");
    check(!sim_flank_support(ctx, st, c, e, w, 1) && sim_flank_support(ctx, st, c, e, e, 1),
          "Distinguish departure from the support of another unit");
    st.tiles[c].nbr[3] = -1;
    check(!sim_flank_support(ctx, st, c, e, e, 1), "An unseen neighbor cannot supply flank support");
    st.tiles[c].ext_hostile_unit_mask |= 1u << 3;
    check(sim_flank_support(ctx, st, c, e, e, 1), "Keep visible flank support beyond the cluster");
}

void test_pincer_envelopment_before_assault(const CombatDefinitions& defs) {
    auto tb = make_board(8, 5);
    const int w = 8;
    const int enemy_tile = idx(w, 4, 2);   // center
    const int main_tile = idx(w, 3, 2);    // West neighbor (dir 3 of enemy)
    const int opp_hex = idx(w, 5, 2);      // East neighbor (dir 0 of enemy — exact opposite of West!)
    const int flanker_tile = idx(w, 6, 2); // 1 hex East of opp_hex (can move to opp_hex!)

    change_territory_owner(tb.pos, enemy_tile, 1);
    change_territory_owner(tb.pos, main_tile, 0);
    change_territory_owner(tb.pos, opp_hex, 0);
    change_territory_owner(tb.pos, flanker_tile, 0);

    // Identical line infantry (Main at West, Flanker able to reach exact East opposite hex) vs sturdy 140-HP enemy:
    // Moving Flanker to opposite hex FIRST drops enemy morale 0 -> -1 BEFORE BOTH attacks (saving HP & dealing +more damage!).
    auto tough_foe = make_unit(tb.pos, defs, 0, 140);
    tough_foe.maximum_strength = 140;
    tb.pos.tiles[static_cast<std::size_t>(enemy_tile)].unit = tough_foe;
    tb.pos.tiles[static_cast<std::size_t>(main_tile)].unit = make_unit(tb.pos, defs, 0, 100);
    tb.pos.tiles[static_cast<std::size_t>(flanker_tile)].unit = make_unit(tb.pos, defs, 0, 100);
    // Keep main infantry anchored on the West anvil; flanker maneuvers onto East opp_hex.
    tb.pos.tiles[static_cast<std::size_t>(main_tile)].unit->movement = 0;

    // Deliberately put Main Infantry FIRST in territory_order!
    set_unit_territory_order(tb.pos, 0, {main_tile, flanker_tile});

    const auto lead = first_ai_unit(tb.pos, 0);
    check(lead.has_value() && lead->source == main_tile, "Test 2: Expected lead to be main_tile");

    OepClusterDiagnostics diag{};
    const auto plan = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag);
    check(plan.has_value(), "Test 2: OEP must return a pincer plan");
    check(plan->source == flanker_tile &&
              (plan->kind == AiPlanKind::move_attack || plan->kind == AiPlanKind::move_or_wait) &&
              plan->intermediate == opp_hex,
          "Test 2: OEP must move Flanker onto exact opposite hex (" + std::to_string(opp_hex) +
              ") BEFORE Main infantry attacks! Got src=" + std::to_string(plan->source) +
              " inter=" + std::to_string(plan->intermediate));

    // Verify applying flanker's move immediately sets has_opposed_enemies(enemy_tile) == true!
    const auto mv = execute_movement(tb.pos, defs, 0, flanker_tile, opp_hex,
                                     tb.battle, tb.battle_rng, tb.platform_rng, true, &tb.hq);
    check(mv.status == MovementStatus::applied, "Test 2: Flanker move must succeed");
    check(has_opposed_enemies(tb.pos, enemy_tile) &&
              tb.pos.tiles[static_cast<std::size_t>(enemy_tile)].unit->morale == -1,
          "Test 2: Flanker landing on opposite hex must trigger live opposed-enemies morale penalty (-1)");
    std::cout << "[PASS] 2. test_pincer_envelopment_before_assault (flanker " << flanker_tile << "->" << opp_hex
              << " before main " << main_tile << ")\n";
}

// =============================================================================
// Test 3: Cavalry Blitz Kill and Occupy (Stationary kill preserves movement -> captures objective!)
// =============================================================================
void test_cavalry_blitz_kill_and_occupy(const CombatDefinitions& defs) {
    auto tb = make_board(8, 5);
    const int w = 8;
    const int obj_city = idx(w, 4, 2);
    const int cav_tile = idx(w, 3, 2);  // stationary cavalry adjacent to obj_city
    const int side_ally = idx(w, 5, 2); // friendly static spent unit on East side (makes flank tempting only if moving? No, cav ALREADY flanks!)

    change_territory_owner(tb.pos, obj_city, 1);
    change_territory_owner(tb.pos, cav_tile, 0);
    change_territory_owner(tb.pos, side_ally, 0);

    // Put a friendly trench on adjacent tile (3,1) so move_attack from (3,1) has higher static tile prior,
    // testing that OEP chooses stationary attack_only to preserve movement for Blitz city occupation!
    const int trap_trench = idx(w, 3, 1);
    change_territory_owner(tb.pos, trap_trench, 0);
    tb.pos.tiles[static_cast<std::size_t>(trap_trench)].installation = 0;
    tb.pos.tiles[static_cast<std::size_t>(trap_trench)].installation_durability = 100;

    tb.pos.tiles[static_cast<std::size_t>(obj_city)].construction = ConstructionSnapshot{0, 3, -1, false, 0, 180, 50, 50};
    tb.pos.tiles[static_cast<std::size_t>(obj_city)].objective = 1;
    tb.pos.tiles[static_cast<std::size_t>(obj_city)].unit = make_unit(tb.pos, defs, 0, 26); // low-HP garrison killable by cavalry!

    tb.pos.tiles[static_cast<std::size_t>(cav_tile)].unit = make_unit(tb.pos, defs, 2, 100); // full-movement cavalry!
    // Add a spent ally on (5,2) (so not in active cluster, just static ally).
    auto spent = make_unit(tb.pos, defs, 0, 80);
    spent.movement = 0;
    spent.attack_blocked = true;
    tb.pos.tiles[static_cast<std::size_t>(side_ally)].unit = spent;

    set_unit_territory_order(tb.pos, 0, {cav_tile});
    const auto lead = first_ai_unit(tb.pos, 0);
    check(lead.has_value() && lead->source == cav_tile, "Test 3: Expected cavalry lead");

    OepClusterDiagnostics diag{};
    const auto plan1 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag);
    check(plan1.has_value() && plan1->kind == AiPlanKind::attack &&
              plan1->source == cav_tile && plan1->intermediate == obj_city,
          "Test 3: Cavalry must choose stationary attack_only (preserving movement for blitz city capture!) "
          "instead of wasting movement on move_attack");

    // Execute blitz kill and verify cavalry retains movement and immediately captures obj_city on next tick!
    apply_plan(tb, defs, 0, *plan1);
    check(!tb.pos.tiles[static_cast<std::size_t>(obj_city)].unit.has_value(), "Test 3: Cavalry blitz must kill garrison");
    check(tb.pos.tiles[static_cast<std::size_t>(cav_tile)].unit->movement > 0,
          "Test 3: Stationary cavalry blitz kill must preserve movement > 0");

    const auto lead2 = first_ai_unit(tb.pos, 0);
    check(lead2.has_value() && lead2->source == cav_tile, "Test 3: Cavalry must remain ready after blitz kill");
    const auto plan2 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead2);
    check(plan2.has_value() && plan2->kind == AiPlanKind::move_or_wait &&
              plan2->source == cav_tile && plan2->intermediate == obj_city,
          "Test 3: Cavalry must immediately blitz-move into and occupy vacated objective city");
    apply_plan(tb, defs, 0, *plan2);
    check(tb.pos.tiles[static_cast<std::size_t>(obj_city)].country == 0,
          "Test 3: Objective city must now belong to country 0");
    std::cout << "[PASS] 3. test_cavalry_blitz_kill_and_occupy (blitz kill + same-turn capture of tile "
              << obj_city << ")\n";
}

// =============================================================================
// Test 4: Tile Unblock & Swap Choreography (Wounded vacates lone chokepoint -> Fresh Guard steps in & attacks!)
// =============================================================================
void test_tile_unblock_and_swap_choreography(const CombatDefinitions& defs) {
    auto tb = make_board(8, 5);
    const int w = 8;
    // Build a 1-hex-wide land causeway at row 2: (1,2) -> (2,2) [fresh] -> (3,2) [wounded chokepoint] -> (4,2) [enemy]
    // Surround the causeway with sea (terrain_id = 1) on rows 1 & 3 around cols 2..4!
    for (int y : {0, 1, 3, 4}) {
        for (int x = 1; x <= 5; ++x) {
            tb.pos.tiles[static_cast<std::size_t>(idx(w, x, y))].terrain_id = 1;
        }
    }
    const int rear_safe = idx(w, 1, 2);
    const int fresh_tile = idx(w, 2, 2);
    const int choke_tile = idx(w, 3, 2);
    const int enemy_tile = idx(w, 4, 2);

    // Give rear_safe a friendly supply city + a step-aside land tile at (1,1) and (2,1) behind the choke!
    const int step_aside = idx(w, 2, 1);
    tb.pos.tiles[static_cast<std::size_t>(step_aside)].terrain_id = 0;
    change_territory_owner(tb.pos, rear_safe, 0);
    change_territory_owner(tb.pos, step_aside, 0);
    change_territory_owner(tb.pos, fresh_tile, 0);
    change_territory_owner(tb.pos, choke_tile, 0);
    change_territory_owner(tb.pos, enemy_tile, 1);

    tb.pos.tiles[static_cast<std::size_t>(rear_safe)].construction = ConstructionSnapshot{0, 2, -1, false, 0, 150, 50, 100};
    tb.pos.tiles[static_cast<std::size_t>(enemy_tile)].unit = make_unit(tb.pos, defs, 0, 52);    // killable by fresh guard (55), deadly to 22-HP wounded!
    tb.pos.tiles[static_cast<std::size_t>(choke_tile)].unit = make_unit(tb.pos, defs, 0, 22);    // wounded blocker on lone choke
    tb.pos.tiles[static_cast<std::size_t>(fresh_tile)].unit = make_unit(tb.pos, defs, 1, 100);   // fresh elite guard behind choke

    // Deliberately put Fresh Guard FIRST in territory_order!
    set_unit_territory_order(tb.pos, 0, {fresh_tile, choke_tile});
    const auto lead = first_ai_unit(tb.pos, 0);
    check(lead.has_value() && lead->source == fresh_tile, "Test 4: Expected Fresh Guard first in territory_order");

    OepClusterDiagnostics diag{};
    const auto plan1 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag);
    check(plan1.has_value(), "Test 4: OEP must produce unblock/swap plan");
    check(plan1->source == choke_tile && plan1->kind == AiPlanKind::move_or_wait && plan1->intermediate != choke_tile,
          "Test 4: OEP must vacate wounded infantry OFF lone chokepoint FIRST! Got src=" +
              std::to_string(plan1->source) + " kind=" + std::to_string(static_cast<int>(plan1->kind)) +
              " inter=" + std::to_string(plan1->intermediate));

    apply_plan(tb, defs, 0, *plan1);
    check(!tb.pos.tiles[static_cast<std::size_t>(choke_tile)].unit.has_value(),
          "Test 4: Chokepoint must be vacated after Tick 1");

    // Tick 2: Fresh Guard must immediately step INTO the chokepoint and attack the enemy!
    const auto lead2 = first_ai_unit(tb.pos, 0);
    check(lead2.has_value() && lead2->source == fresh_tile, "Test 4: Fresh Guard must be ready on Tick 2");
    const auto plan2 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead2);
    check(plan2.has_value() && plan2->source == fresh_tile &&
              plan2->kind == AiPlanKind::move_attack &&
              plan2->intermediate == choke_tile && plan2->destination == enemy_tile,
          "Test 4: Fresh Guard must step into vacated chokepoint and assault enemy!");
    std::cout << "[PASS] 4. test_tile_unblock_and_swap_choreography (wounded " << choke_tile << "->"
              << plan1->intermediate << ", then fresh " << fresh_tile << "->" << choke_tile << " atk " << enemy_tile << ")\n";
}

// =============================================================================
// Test 5: Amphibious Escort Clear & Transport Capture (Hard Wound #2!)
// =============================================================================
void test_amphibious_escort_clear_and_transport_capture(const CombatDefinitions& defs) {
    auto tb = make_board(8, 5);
    const int w = 8;
    // West half (cols 0..3) is Sea; East half (cols 4..7) is hostile island coast!
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x <= 3; ++x) {
            tb.pos.tiles[static_cast<std::size_t>(idx(w, x, y))].terrain_id = 1; // sea
        }
    }
    const int coastal_city = idx(w, 4, 2); // coastal hostile city adjacent to sea (3,2)!
    const int transport_sea = idx(w, 3, 2); // embarked transport adjacent to coastal_city!
    const int warship_sea = idx(w, 2, 2);   // escort warship at range 2 of coastal_city!

    change_territory_owner(tb.pos, coastal_city, 1);
    change_territory_owner(tb.pos, transport_sea, 0);
    change_territory_owner(tb.pos, warship_sea, 0);

    tb.pos.tiles[static_cast<std::size_t>(coastal_city)].construction = ConstructionSnapshot{0, 3, -1, false, 0, 160, 50, 70};
    tb.pos.tiles[static_cast<std::size_t>(coastal_city)].objective = 1;
    tb.pos.tiles[static_cast<std::size_t>(coastal_city)].unit = make_unit(tb.pos, defs, 0, 42); // garrison killable by escort warship!

    auto transport = make_unit(tb.pos, defs, 0, 100);
    transport.transported = true;
    transport.movement = 2;
    tb.pos.tiles[static_cast<std::size_t>(transport_sea)].unit = transport;

    auto warship = make_unit(tb.pos, defs, 4, 100); // navy escort warship (range 1..2)
    tb.pos.tiles[static_cast<std::size_t>(warship_sea)].unit = warship;

    // Deliberately put Embarked Transport FIRST in territory_order!
    set_unit_territory_order(tb.pos, 0, {transport_sea, warship_sea});

    // Verify A3N classifies BOTH as amphibious_coupled Pivotal peers!
    const auto tiers = classify_unit_tiers(tb.pos, defs, 0, tb.bounds);
    bool found_ship = false, found_trans = false;
    for (const auto& t : tiers) {
        if (t.tile == warship_sea) {
            found_ship = (t.tier == UnitAbstractionTier::pivotal && t.amphibious_coupled);
        }
        if (t.tile == transport_sea) {
            found_trans = (t.tier == UnitAbstractionTier::pivotal && t.amphibious_coupled);
        }
    }
    check(found_ship && found_trans,
          "Test 5: A3N must classify both escort warship and embarked transport as amphibious_coupled Pivotal peers");

    const auto lead = first_ai_unit(tb.pos, 0);
    check(lead.has_value() && lead->source == transport_sea, "Test 5: Expected transport first in territory_order");

    OepClusterDiagnostics diag{};
    const auto plan1 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag);
    check(plan1.has_value() && diag.amphibious_cluster, "Test 5: OEP must recognize amphibious cluster");
    check(plan1->source == warship_sea && plan1->kind == AiPlanKind::attack && plan1->intermediate == coastal_city,
          "Test 5: Escort Warship must bombard & clear coastal city FIRST before Transport lands! Got src=" +
              std::to_string(plan1->source) + " kind=" + std::to_string(static_cast<int>(plan1->kind)));

    // Execute escort bombardment -> garrison dies -> Tick 2 Transport disembarks & captures coastal city!
    apply_plan(tb, defs, 0, *plan1);
    check(!tb.pos.tiles[static_cast<std::size_t>(coastal_city)].unit.has_value(),
          "Test 5: Escort warship must clear coastal city garrison");

    const auto lead2 = first_ai_unit(tb.pos, 0);
    check(lead2.has_value() && lead2->source == transport_sea, "Test 5: Transport must be ready after warship fires");
    const auto plan2 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead2);
    check(plan2.has_value() && plan2->source == transport_sea &&
              plan2->kind == AiPlanKind::move_or_wait && plan2->intermediate == coastal_city,
          "Test 5: Embarked Transport must immediately disembark and capture vacated coastal city!");
    apply_plan(tb, defs, 0, *plan2);
    check(tb.pos.tiles[static_cast<std::size_t>(coastal_city)].country == 0,
          "Test 5: Coastal city must belong to country 0 after amphibious clear->capture");
    std::cout << "[PASS] 5. test_amphibious_escort_clear_and_transport_capture (warship " << warship_sea
              << " clears -> transport " << transport_sea << " captures " << coastal_city << ")\n";
}

// =============================================================================
// Test 6: Paper #5 Ply-2 Avoids Suicidal City Capture AND Saves Artillery from 3-Hex Cavalry!
// =============================================================================
void test_ply2_avoids_suicidal_city_capture_and_saves_artillery(const CombatDefinitions& defs) {
    // --- Part 6A: Suicidal 30-HP city capture trap ---
    {
        auto tb = make_board(8, 5);
        const int w = 8;
        const int inf_tile = idx(w, 2, 2);
        const int trap_city = idx(w, 3, 2); // vacant hostile Lv3 city 1 hex away!
        const int foe1 = idx(w, 4, 2);      // healthy enemy infantry adjacent East of trap_city
        const int foe2 = idx(w, 4, 1);      // second healthy enemy infantry adjacent NE of trap_city!
        const int safe_rear = idx(w, 1, 2); // safe own city behind inf_tile

        change_territory_owner(tb.pos, safe_rear, 0);
        change_territory_owner(tb.pos, inf_tile, 0);
        change_territory_owner(tb.pos, trap_city, 1);
        change_territory_owner(tb.pos, foe1, 1);
        change_territory_owner(tb.pos, foe2, 1);

        tb.pos.tiles[static_cast<std::size_t>(safe_rear)].construction = ConstructionSnapshot{0, 2, -1, false, 0, 150, 50, 100};
        tb.pos.tiles[static_cast<std::size_t>(trap_city)].construction = ConstructionSnapshot{0, 3, -1, false, 0, 180, 50, 60};
        tb.pos.tiles[static_cast<std::size_t>(inf_tile)].unit = make_unit(tb.pos, defs, 0, 30); // fragile 30-HP infantry!
        tb.pos.tiles[static_cast<std::size_t>(foe1)].unit = make_unit(tb.pos, defs, 1, 100);
        tb.pos.tiles[static_cast<std::size_t>(foe2)].unit = make_unit(tb.pos, defs, 1, 100);

        set_unit_territory_order(tb.pos, 0, {inf_tile});
        const auto lead = first_ai_unit(tb.pos, 0);
        check(lead.has_value(), "Test 6A: Expected lead unit");

        // With Flexible Horizon ENABLED: must NOT walk into trap_city!
        OepClusterDiagnostics diag_flex{};
        const auto plan_flex = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag_flex);
        check(plan_flex.has_value() && diag_flex.used_flexible_horizon && diag_flex.total_ply2_evals > 0,
              "Test 6A: Flexible horizon must execute Ply-2 evaluations");
        check(plan_flex->intermediate != trap_city,
              "Test 6A: Flexible horizon must NOT walk 30-HP unit into 2-enemy recapture trap (got inter=" +
                  std::to_string(plan_flex->intermediate) + ")");

        // With Flexible Horizon DISABLED (Ply-1 only): falls straight into the suicidal city capture trap!
        auto defs_no_flex = defs;
        defs_no_flex.ai_ablation.disable_flexible_horizon = true;
        OepClusterDiagnostics diag_no_flex{};
        const auto plan_no_flex = plan_oep_tactical_action(tb.pos, defs_no_flex, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag_no_flex);
        check(plan_no_flex.has_value() && !diag_no_flex.used_flexible_horizon,
              "Test 6A: Ablated run must skip Ply-2");
        check(plan_no_flex->kind == AiPlanKind::move_or_wait && plan_no_flex->intermediate == trap_city,
              "Test 6A: disable_flexible_horizon (Ply-1 only) should fall for the greedy city-capture trap!");
    }

    // --- Part 6B: Keep Artillery screened from 3-hex Enemy Cavalry ---
    {
        auto tb = make_board(9, 5);
        const int w = 9;
        // Build a narrow pass on row 2 so friendly infantry at (3,2) screens artillery at (2,2) from enemy cavalry at (6,2)!
        // Constrict row 3 at col 3..5 and (2,1) with sea. Exposed hex (3,1) is the UNIQUE firing hex in range 2 of
        // enemy_bait at (5,0) — stepping onto (3,1) exposes artillery directly to 3-hex enemy cavalry at (6,2)!
        for (int x = 3; x <= 5; ++x) {
            tb.pos.tiles[static_cast<std::size_t>(idx(w, x, 3))].terrain_id = 1; // sea South
        }
        tb.pos.tiles[static_cast<std::size_t>(idx(w, 2, 0))].terrain_id = 1;
        tb.pos.tiles[static_cast<std::size_t>(idx(w, 3, 0))].terrain_id = 1;
        tb.pos.tiles[static_cast<std::size_t>(idx(w, 2, 1))].terrain_id = 1;

        const int art_safe = idx(w, 2, 2);     // screened behind friendly infantry at (3,2)!
        const int screen_inf = idx(w, 3, 2);   // spent friendly infantry screen on row 2
        const int exposed_hex = idx(w, 3, 1);  // unscreened forward hex: range 2 from (5,0) and inside 3-hex cav reach from (6,2)!
        const int enemy_bait = idx(w, 5, 0);   // enemy infantry at range 2 ONLY from exposed_hex (3,1) (range 3 from 2,2 & 4,2!)
        const int enemy_cav = idx(w, 6, 2);    // enemy cavalry 3 hexes away (mv 6 -> rides 6,2 -> 5,2 -> 4,1 -> smashes 3,1!)

        change_territory_owner(tb.pos, art_safe, 0);
        change_territory_owner(tb.pos, screen_inf, 0);
        change_territory_owner(tb.pos, exposed_hex, 0);
        change_territory_owner(tb.pos, enemy_bait, 1);
        change_territory_owner(tb.pos, enemy_cav, 1);

        // Give enemy heavy cavalry strong attack (5 dice * 16 = 80 dmg -> kills 65-HP exposed artillery!)
        auto defs_cav = defs;
        defs_cav.armies[2].minimum_attack = 16;
        defs_cav.armies[2].maximum_attack = 16;
        defs_cav.armies[2].grade = 1;
        defs_cav.armies[2].movement = 6;

        auto art = make_unit(tb.pos, defs_cav, 3, 65); // moderately damaged artillery (65 HP) — cavalry raid kills it!
        art.movement = 4; // reaches exposed_hex (3,1) via friendly screen (3,2), or stays safely screened at (2,2)!
        tb.pos.tiles[static_cast<std::size_t>(art_safe)].unit = art;

        auto screen = make_unit(tb.pos, defs_cav, 1, 100);
        screen.movement = 0;
        screen.attack_blocked = true; // static screen already in position on (3,2)!
        tb.pos.tiles[static_cast<std::size_t>(screen_inf)].unit = screen;

        tb.pos.tiles[static_cast<std::size_t>(enemy_bait)].unit = make_unit(tb.pos, defs_cav, 0, 100);
        tb.pos.tiles[static_cast<std::size_t>(enemy_cav)].unit = make_unit(tb.pos, defs_cav, 2, 100);

        set_unit_territory_order(tb.pos, 0, {art_safe});
        const auto lead = first_ai_unit(tb.pos, 0);
        check(lead.has_value() && lead->source == art_safe, "Test 6B: Expected artillery lead");

        // With Flexible Horizon ENABLED: artillery must NOT step out past the screen onto exposed_hex (3,1) or (4,2)!
        const int exposed_east = idx(w, 4, 2);
        OepClusterDiagnostics diag_flex{};
        const auto plan_flex = plan_oep_tactical_action(tb.pos, defs_cav, tb.battle, 0, tb.bounds, *lead, nullptr, {}, nullptr, &diag_flex);
        check(plan_flex.has_value() && diag_flex.used_flexible_horizon, "Test 6B: Expected flex horizon active");
        check(plan_flex->intermediate != exposed_hex && plan_flex->intermediate != exposed_east,
              "Test 6B: Flexible horizon must keep artillery screened instead of stepping onto exposed hexes (" +
                  std::to_string(exposed_hex) + "/" + std::to_string(exposed_east) + ") in 3-hex enemy cavalry reach!");

        // With Flexible Horizon DISABLED: steps out past screen to fire!
        defs_cav.ai_ablation.disable_flexible_horizon = true;
        const auto plan_no_flex = plan_oep_tactical_action(tb.pos, defs_cav, tb.battle, 0, tb.bounds, *lead);
        check(plan_no_flex.has_value() && plan_no_flex->kind == AiPlanKind::move_attack &&
                  (plan_no_flex->intermediate == exposed_hex || plan_no_flex->intermediate == exposed_east),
              "Test 6B: disable_flexible_horizon (Ply-1 only) should greedily move artillery past screen to shoot!");
    }
    std::cout << "[PASS] 6. test_ply2_avoids_suicidal_city_capture_and_saves_artillery (6A trap + 6B 3-hex cav screen)\n";
}

// =============================================================================
// Test 7: Paper #5 Ply-3 Two-Turn Siege Breach Then Storm
// =============================================================================
void test_ply3_two_turn_siege_breach_then_storm(const CombatDefinitions& defs) {
    auto tb = make_board(8, 5);
    const int w = 8;
    // Walled Lv6 fortress city at (4,2). Heavy siege artillery at (2,2) [range 2],
    // assault infantry screening at (2,1) [distance 2 from (4,2), can rush (3,2) to move_attack on Turn 1 OR hold/screen for Turn 2!].
    const int city = idx(w, 4, 2);
    const int assault_hex = idx(w, 3, 2);
    const int art_tile = idx(w, 2, 2);
    const int inf_tile = idx(w, 2, 1);

    change_territory_owner(tb.pos, city, 1);
    change_territory_owner(tb.pos, assault_hex, 0);
    change_territory_owner(tb.pos, art_tile, 0);
    change_territory_owner(tb.pos, inf_tile, 0);

    // Lv6 heavily fortified city at durability = 74 with 150/165 HP garrison:
    // - Turn 1 heavy artillery salvo (68 dmg, dur_loss 24) drops walls 74 -> 50 (damaged) & garrison 150 -> 82 HP (49.7% = 4 dice = 40 counter!).
    // - Tick 2 Ply-1 ONLY: elite inf (48 dmg vs 40 counter = +10) impatiently rushes Lv6 walls!
    // - Tick 2 Flexible 2-Turn Horizon: holds at (2,1) (0 dmg!) so Turn-2 refreshed artillery kills 82 HP & ruins walls <30% for 0-loss capture!
    tb.pos.tiles[static_cast<std::size_t>(city)].construction = ConstructionSnapshot{0, 6, -1, false, 0, 260, 60, 74};
    tb.pos.tiles[static_cast<std::size_t>(city)].objective = 1;
    auto garrison = make_unit(tb.pos, defs, 0, 150);
    garrison.maximum_strength = 165;
    tb.pos.tiles[static_cast<std::size_t>(city)].unit = garrison;

    auto art = make_unit(tb.pos, defs, 5, 100);
    art.movement = 0;
    tb.pos.tiles[static_cast<std::size_t>(art_tile)].unit = art;

    auto inf = make_unit(tb.pos, defs, 1, 100); // elite infantry screening artillery at distance 2 from city!
    inf.movement = 4;
    tb.pos.tiles[static_cast<std::size_t>(inf_tile)].unit = inf;

    set_unit_territory_order(tb.pos, 0, {inf_tile, art_tile});

    // Tick 1: Verify OEP fires Siege Artillery FIRST to breach the Lv6 wall!
    const auto lead1 = first_ai_unit(tb.pos, 0);
    check(lead1.has_value() && lead1->source == inf_tile, "Test 7: Expected inf first in territory_order");
    OepClusterDiagnostics diag1{};
    const auto plan1 = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead1, nullptr, {}, nullptr, &diag1);
    check(plan1.has_value() && plan1->source == art_tile && plan1->kind == AiPlanKind::attack && plan1->intermediate == city,
          "Test 7: Turn 1 must fire siege artillery FIRST to breach Lv6 city walls");
    check(diag1.used_flexible_horizon && diag1.used_ply3_continuation && diag1.total_ply3_evals > 0,
          "Test 7: Flexible 2-turn horizon must run Ply-3 continuation rollouts!");

    // Settle artillery's Turn-1 breach shot. Now artillery is spent (refreshes on Turn 2 via Ply-3 spent_friendlies!).
    apply_plan(tb, defs, 0, *plan1);
    const int dur_after_art = tb.pos.tiles[static_cast<std::size_t>(city)].construction->durability;
    check(dur_after_art < 70 && dur_after_art >= 30,
          "Test 7: Turn 1 artillery salvo should breach city into damaged tier (30..69), got " + std::to_string(dur_after_art));

    // Tick 2: Only infantry is ready (artillery is spent at art_tile, tracked in spent_friendlies for Ply-3!).
    // With Flexible Horizon ENABLED: infantry holds screen (does NOT prematurely rush assault_hex & bleed against damaged Lv6 walls!)
    // because Ply-3 sees artillery fires a 2nd breaching salvo on Turn 2, letting fresh infantry capture with zero loss!
    const auto lead2 = first_ai_unit(tb.pos, 0);
    check(lead2.has_value() && lead2->source == inf_tile, "Test 7: Expected infantry ready on Tick 2");
    OepClusterDiagnostics diag2{};
    const auto plan2_flex = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead2, nullptr, {}, nullptr, &diag2);
    check(plan2_flex.has_value() && diag2.used_flexible_horizon && diag2.used_ply3_continuation,
          "Test 7: Tick 2 must evaluate Ply-2 + Ply-3 continuation");
    check(plan2_flex->kind != AiPlanKind::move_attack && plan2_flex->kind != AiPlanKind::attack,
          "Test 7: Flexible 2-turn horizon must hold/screen infantry on Turn 1 rather than impatiently storming Lv6 walls! "
          "Got kind=" + std::to_string(static_cast<int>(plan2_flex->kind)));

    // Verify Ply-1 only (disable_flexible_horizon) impatiently move_attacks right away!
    auto defs_no_flex = defs;
    defs_no_flex.ai_ablation.disable_flexible_horizon = true;
    const auto plan2_no_flex = plan_oep_tactical_action(tb.pos, defs_no_flex, tb.battle, 0, tb.bounds, *lead2);
    check(plan2_no_flex.has_value() && plan2_no_flex->kind == AiPlanKind::move_attack && plan2_no_flex->destination == city,
          "Test 7: disable_flexible_horizon (Ply-1 only) should impatiently rush-assault on Turn 1");
    std::cout << "[PASS] 7. test_ply3_two_turn_siege_breach_then_storm (ply3_evals=" << diag1.total_ply3_evals
              << "+" << diag2.total_ply3_evals << ", dur=" << dur_after_art << " -> holds for Turn-2 storm!)\n";
}

// =============================================================================
// Test 8: Paper #5 Ply-2 Supply & Encirclement Salient Avoidance
// =============================================================================
void test_ply2_supply_and_encirclement_avoidance(const CombatDefinitions& defs) {
    auto tb = make_board(8, 5);
    const int w = 8;
    // Friendly infantry at (2,2) backed by friendly line at (1,2).
    // Tempting forward salient hex (3,2) lets infantry strike a low-HP enemy bait at (4,2) with NO flanking penalty in Ply-1!
    // HOWEVER, two healthy enemy infantry at (5,1) and (5,3) + (5,2) are out of reach of (2,2), yet step onto (3,1)/(3,3)/(4,2)
    // on Ply-2 to surround & focus-fire our infantry inside the dead-end salient (3,2)!
    const int start_tile = idx(w, 2, 2);
    const int ally_back = idx(w, 1, 2);
    const int salient = idx(w, 3, 2);
    const int foe_east = idx(w, 4, 2);
    const int foe_ne = idx(w, 5, 1);  // distance 3 from (3,2) [reaches (3,1) on Ply-2!], distance 4 from (2,2) [cannot reach (2,2)!]
    const int foe_se = idx(w, 5, 3);  // distance 3 from (3,2) [reaches (3,3) on Ply-2!], distance 4 from (2,2) [cannot reach (2,2)!]
    const int foe_far = idx(w, 6, 2); // distance 3 from (3,2) [reaches (4,2) on Ply-2!], distance 4 from (2,2) [cannot reach (2,2)!]

    // Constrict rear exits around (2,2) so (2,2) is safely anchored behind ally_back, while (3,2) sticks out into enemy jaws!
    tb.pos.tiles[static_cast<std::size_t>(idx(w, 2, 1))].terrain_id = 1;
    tb.pos.tiles[static_cast<std::size_t>(idx(w, 2, 3))].terrain_id = 1;
    tb.pos.tiles[static_cast<std::size_t>(idx(w, 1, 1))].terrain_id = 1;
    tb.pos.tiles[static_cast<std::size_t>(idx(w, 1, 3))].terrain_id = 1;

    change_territory_owner(tb.pos, ally_back, 0);
    change_territory_owner(tb.pos, start_tile, 0);
    change_territory_owner(tb.pos, salient, 0);
    change_territory_owner(tb.pos, foe_east, 1);
    change_territory_owner(tb.pos, foe_ne, 1);
    change_territory_owner(tb.pos, foe_se, 1);
    change_territory_owner(tb.pos, foe_far, 1);

    auto inf = make_unit(tb.pos, defs, 1, 95);
    inf.movement = 2; // can step 1 hex into salient (3,2) to kill bait (4,2), or hold safe line at (2,2)!
    tb.pos.tiles[static_cast<std::size_t>(start_tile)].unit = inf;

    auto back = make_unit(tb.pos, defs, 0, 100);
    back.movement = 0;
    back.attack_blocked = true;
    tb.pos.tiles[static_cast<std::size_t>(ally_back)].unit = back;

    tb.pos.tiles[static_cast<std::size_t>(foe_east)].unit = make_unit(tb.pos, defs, 0, 35); // tempting killable bait in salient!
    tb.pos.tiles[static_cast<std::size_t>(foe_ne)].unit = make_unit(tb.pos, defs, 1, 100);
    tb.pos.tiles[static_cast<std::size_t>(foe_se)].unit = make_unit(tb.pos, defs, 1, 100);
    tb.pos.tiles[static_cast<std::size_t>(foe_far)].unit = make_unit(tb.pos, defs, 1, 100);

    FrontOrder order{};
    order.mission = FrontMission::advance;
    order.target = foe_east;

    set_unit_territory_order(tb.pos, 0, {start_tile});
    const auto lead = first_ai_unit(tb.pos, 0);
    check(lead.has_value(), "Test 8: Expected lead unit");

    OepClusterDiagnostics diag_flex{};
    const auto plan_flex = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, &order, {}, nullptr, &diag_flex);
    check(plan_flex.has_value() && diag_flex.used_flexible_horizon, "Test 8: Expected flex horizon active");
    check(plan_flex->intermediate != salient,
          "Test 8: Ply-2 must avoid stepping into 1-hex encirclement salient (" + std::to_string(salient) +
              ")! got kind=" + std::to_string(static_cast<int>(plan_flex->kind)) +
              " inter=" + std::to_string(plan_flex->intermediate) +
              " ply1=" + std::to_string(diag_flex.best_ply1_score) +
              " ply2=" + std::to_string(diag_flex.best_ply2_delta) +
              " ply3=" + std::to_string(diag_flex.best_ply3_gain) +
              " tot=" + std::to_string(diag_flex.best_total_score) +
              " foes=" + std::to_string(diag_flex.cluster_enemy_count));

    auto defs_no_flex = defs;
    defs_no_flex.ai_ablation.disable_flexible_horizon = true;
    const auto plan_no_flex = plan_oep_tactical_action(tb.pos, defs_no_flex, tb.battle, 0, tb.bounds, *lead, &order);
    check(plan_no_flex.has_value() && plan_no_flex->intermediate == salient,
          "Test 8: disable_flexible_horizon (Ply-1 only) should step into the tempting salient to strike bait!");
    std::cout << "[PASS] 8. test_ply2_supply_and_encirclement_avoidance (avoided salient " << salient << ")\n";
}

// =============================================================================
// Test 9: Paper #6 A3N Asymmetric Tiering & >= 2x Speedup (30x20 board, p95 < 1.0 ms!)
// =============================================================================
void test_a3n_asymmetric_tiering_and_speedup(const CombatDefinitions& defs) {
    const int w = 30;
    const int h = 20;
    auto tb = make_board(w, h, false);

    // Place 6 Pivotal front-line units across two active Eastern sectors (North rows 3..5 + South rows 13..15)
    // facing hostile garrisons & frontline enemies at col 25.
    std::vector<int> all_own_units;
    for (int r : {3, 4, 5, 13, 14, 15}) {
        const int ft = idx(w, 23, r);
        change_territory_owner(tb.pos, ft, 0);
        const std::size_t def_i = (r % 3 == 0) ? 3 : ((r % 3 == 1) ? 0 : 2);
        tb.pos.tiles[static_cast<std::size_t>(ft)].unit = make_unit(tb.pos, defs, def_i, 100);
        all_own_units.push_back(ft);
    }
    for (int r : {4, 5, 14, 15}) {
        const int et = idx(w, 25, r);
        change_territory_owner(tb.pos, et, 1);
        tb.pos.tiles[static_cast<std::size_t>(et)].unit = make_unit(tb.pos, defs, 0, 100);
    }
    tb.pos.tiles[static_cast<std::size_t>(idx(w, 25, 4))].construction = ConstructionSnapshot{0, 3, -1, false, 0, 180, 50, 80};
    tb.pos.tiles[static_cast<std::size_t>(idx(w, 25, 14))].construction = ConstructionSnapshot{0, 3, -1, false, 0, 180, 50, 80};

    // Place 24 Routine rear-echelon units far West (cols 1..6, rows 2..17, distance >= 17 from front!).
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 6; ++c) {
            const int rt = idx(w, 1 + c * 2, 2 + r * 4);
            change_territory_owner(tb.pos, rt, 0);
            tb.pos.tiles[static_cast<std::size_t>(rt)].unit = make_unit(tb.pos, defs, 0, 100);
            all_own_units.push_back(rt);
        }
    }
    check(all_own_units.size() == 30, "Test 9: Expected exactly 30 friendly units (6 pivotal + 24 routine)");

    // Verify A3N classification counts!
    const auto tiers = classify_unit_tiers(tb.pos, defs, 0, tb.bounds);
    int n_piv = 0, n_act = 0, n_rou = 0;
    for (const auto& t : tiers) {
        if (t.tier == UnitAbstractionTier::pivotal) ++n_piv;
        else if (t.tier == UnitAbstractionTier::active) ++n_act;
        else ++n_rou;
    }
    check(n_piv == 6 && n_rou == 24,
          "Test 9: Expected 6 pivotal and 24 routine units, got piv=" + std::to_string(n_piv) +
              " act=" + std::to_string(n_act) + " rou=" + std::to_string(n_rou));

    auto defs_no_a3n = defs;
    defs_no_a3n.ai_ablation.disable_asymmetric_abstraction = true;
    [[maybe_unused]] const ScopedTimingPin timing_pin{};

    const auto run_k_sweeps = [&](const CombatDefinitions& run_defs, int reps) -> double {
        const auto ts = std::chrono::steady_clock::now();
        for (int r = 0; r < reps; ++r) {
            for (int u_tile : all_own_units) {
                const AiUnitRequest req{u_tile, {AiCategory::wait, AiCategory::tactical_move, AiCategory::attack}};
                (void)plan_oep_tactical_action(tb.pos, run_defs, tb.battle, 0, tb.bounds, req);
            }
        }
        const auto te = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(te - ts).count();
    };

    // Sustained ~100ms warm-up on pinned P-core across both paths so CPU P-state reaches steady turbo clock
    // before timed pairs begin (prevents cold-launch EcoQoS / E-core / base-clock A3N skew).
    for (int warm_i = 0; warm_i < 16; ++warm_i) {
        (void)run_k_sweeps(defs, 1);
        (void)run_k_sweeps(defs_no_a3n, 1);
    }
    for (int warm_extra = 0; warm_extra < 24; ++warm_extra) {
        (void)run_k_sweeps(defs, 1);
        (void)run_k_sweeps(defs_no_a3n, 1);
    }

    // Paired, order-alternating 3-rep blocks; per-pair speedup median cancels steady clock-rate scaling
    // and rejects isolated OS quantum preemptions.
    constexpr int kPairs = 7;
    constexpr int kBlockReps = 3;
    struct PairSample {
        double speedup;
        double a3n_ms;
        double full_ms;
    };
    std::vector<PairSample> pair_samples(static_cast<std::size_t>(kPairs), PairSample{0.0, 0.0, 0.0});
    for (int s = 0; s < kPairs; ++s) {
        double a3n_ms = 0.0;
        double full_ms = 0.0;
        if ((s & 1) == 0) {
            a3n_ms = run_k_sweeps(defs, kBlockReps);
            full_ms = run_k_sweeps(defs_no_a3n, kBlockReps);
        } else {
            full_ms = run_k_sweeps(defs_no_a3n, kBlockReps);
            a3n_ms = run_k_sweeps(defs, kBlockReps);
        }
        pair_samples[static_cast<std::size_t>(s)] = PairSample{full_ms / std::max(0.001, a3n_ms), a3n_ms, full_ms};
    }
    std::sort(pair_samples.begin(), pair_samples.end(), [](const PairSample& a, const PairSample& b) {
        return a.speedup < b.speedup;
    });
    const PairSample& med_pair = pair_samples[pair_samples.size() / 2];
    const double speedup = med_pair.speedup;

    // Separate per-unit latency distribution pass for p95_all & p95_pivotal (< 1.0 ms gate).
    constexpr int kReps = 9;
    std::vector<double> a3n_call_ms;
    a3n_call_ms.reserve(static_cast<std::size_t>(kReps) * all_own_units.size());
    std::vector<double> piv_call_ms;
    piv_call_ms.reserve(static_cast<std::size_t>(kReps) * 6);
    for (int rep = 0; rep < kReps; ++rep) {
        for (int u_tile : all_own_units) {
            const AiUnitRequest req{u_tile, {AiCategory::wait, AiCategory::tactical_move, AiCategory::attack}};
            OepClusterDiagnostics d{};
            const auto cs = std::chrono::steady_clock::now();
            (void)plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, req, nullptr, {}, nullptr, &d);
            const auto ce = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(ce - cs).count();
            a3n_call_ms.push_back(ms);
            if (d.ran_oep) piv_call_ms.push_back(ms);
        }
    }

    std::sort(a3n_call_ms.begin(), a3n_call_ms.end());
    std::sort(piv_call_ms.begin(), piv_call_ms.end());
    const double p95_all = a3n_call_ms[static_cast<std::size_t>(a3n_call_ms.size() * 95 / 100)];
    const double p95_piv = piv_call_ms[static_cast<std::size_t>(piv_call_ms.size() * 95 / 100)];

    check(speedup >= 2.0,
          "Test 9: A3N must achieve >= 2.0x speedup over disable_asymmetric_abstraction, got " +
              std::to_string(speedup) + "x (median_pair a3n=" + std::to_string(med_pair.a3n_ms) +
              "ms, full=" + std::to_string(med_pair.full_ms) + "ms)");
    check(p95_all < 1.0 && p95_piv < 1.0,
          "Test 9: p95 latency must be < 1.0 ms (p95_all=" + std::to_string(p95_all) +
              "ms, p95_piv=" + std::to_string(p95_piv) + "ms)");

    std::cout << std::fixed << std::setprecision(3)
              << "[PASS] 9. test_a3n_asymmetric_tiering_and_speedup (piv=" << n_piv << ", rou=" << n_rou
              << ", speedup=" << speedup << "x, p95_all=" << p95_all << "ms, p95_piv=" << p95_piv << "ms)\n";
}

// =============================================================================
// Test 10: Fog-of-War Zero Leakage (P1/P2a/P2b/P3), Zero RNG Mutation, and Sovereignty!
// =============================================================================
void test_fog_zero_leakage_zero_rng_and_sovereignty(const CombatDefinitions& defs) {
    // --- Part 10A & 10B: P1 / P2a / P2b / P3 Fog Zero-Leakage + Zero RNG Mutation ---
    {
        const int w = 20, h = 10;
        auto tb = make_board(w, h, true);
        const int own_art = idx(w, 2, 5);
        const int own_inf = idx(w, 3, 5);
        const int vis_foe = idx(w, 4, 5);
        const int fog_tile_a = idx(w, 17, 5); // far East inside fog of war!
        const int fog_tile_b = idx(w, 16, 4);
        const int fog_city = idx(w, 18, 5);

        change_territory_owner(tb.pos, own_art, 0);
        change_territory_owner(tb.pos, own_inf, 0);
        change_territory_owner(tb.pos, vis_foe, 1);
        change_territory_owner(tb.pos, fog_tile_a, 1);
        change_territory_owner(tb.pos, fog_tile_b, 1);
        change_territory_owner(tb.pos, fog_city, 1);

        tb.pos.tiles[static_cast<std::size_t>(vis_foe)].construction = ConstructionSnapshot{0, 3, -1, false, 0, 150, 50, 76};
        tb.pos.tiles[static_cast<std::size_t>(fog_city)].construction = ConstructionSnapshot{0, 4, -1, false, 0, 200, 50, 100};
        tb.pos.tiles[static_cast<std::size_t>(own_art)].unit = make_unit(tb.pos, defs, 3, 100);
        tb.pos.tiles[static_cast<std::size_t>(own_inf)].unit = make_unit(tb.pos, defs, 0, 100);
        tb.pos.tiles[static_cast<std::size_t>(vis_foe)].unit = make_unit(tb.pos, defs, 0, 95);
        tb.pos.tiles[static_cast<std::size_t>(fog_tile_a)].unit = make_unit(tb.pos, defs, 0, 100);

        const auto vis = compute_theater_visibility(tb.pos, defs, 0);
        check(is_tile_directly_visible(tb.pos, vis, vis_foe), "Test 10: Front enemy must be directly visible");
        check(!is_tile_directly_visible(tb.pos, vis, fog_tile_a) &&
                  !is_tile_directly_visible(tb.pos, vis, fog_tile_b) &&
                  !is_tile_directly_visible(tb.pos, vis, fog_city),
              "Test 10: Far East tiles must be strictly shrouded in fog");

        const auto belief0 = build_theater_belief_state(tb.pos, defs, tb.battle, 0, vis);
        const auto lead = first_ai_unit(tb.pos, 0);
        check(lead.has_value(), "Test 10: Expected lead unit");

        // Record all 3 RNG states before calling OEP.
        const auto br_before = tb.battle_rng.state();
        const auto pr_before = tb.platform_rng.state();
        const auto sr_before = tb.strategy_rng.state();

        OepClusterDiagnostics base_diag{};
        const auto base_plan = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead, nullptr, vis, &belief0, &base_diag);
        check(base_plan.has_value() && base_diag.ran_oep, "Test 10: Baseline OEP plan must succeed");

        check(tb.battle_rng.state() == br_before &&
                  tb.platform_rng.state() == pr_before &&
                  tb.strategy_rng.state() == sr_before,
              "Test 10B: OEP must NOT mutate BattleRandom, PlatformRandom, or StrategyRandom!");

        // P1: Add & relocate hidden enemy units in fog.
        auto p1 = tb;
        p1.pos.tiles[static_cast<std::size_t>(fog_tile_a)].unit.reset();
        p1.pos.tiles[static_cast<std::size_t>(fog_tile_b)].unit = make_unit(p1.pos, defs, 5, 100);
        p1.pos.tiles[static_cast<std::size_t>(fog_city)].unit = make_unit(p1.pos, defs, 2, 100);
        const auto b1 = build_theater_belief_state(p1.pos, defs, p1.battle, 0, vis);
        OepClusterDiagnostics d1{};
        const auto plan_p1 = plan_oep_tactical_action(p1.pos, defs, p1.battle, 0, p1.bounds, *lead, nullptr, vis, &b1, &d1);
        check(plan_p1 == base_plan && d1 == base_diag, "Test 10A P1: Hidden unit placement leaked into OEP!");

        // P2a: Perturb hidden enemy HP / veteran / commander in fog.
        auto p2a = tb;
        p2a.pos.tiles[static_cast<std::size_t>(fog_tile_a)].unit->strength = 17;
        p2a.pos.tiles[static_cast<std::size_t>(fog_tile_a)].unit->veteran_level = 5;
        const auto b2a = build_theater_belief_state(p2a.pos, defs, p2a.battle, 0, vis);
        OepClusterDiagnostics d2a{};
        const auto plan_p2a = plan_oep_tactical_action(p2a.pos, defs, p2a.battle, 0, p2a.bounds, *lead, nullptr, vis, &b2a, &d2a);
        check(plan_p2a == base_plan && d2a == base_diag, "Test 10A P2a: Hidden unit strength/stats leaked into OEP!");

        // P2b: Swap hidden enemy category/type & put hidden enemy inside unseen city.
        auto p2b = tb;
        p2b.pos.tiles[static_cast<std::size_t>(fog_tile_a)].unit->definition_index = 5; // heavy artillery
        p2b.pos.tiles[static_cast<std::size_t>(fog_city)].unit = make_unit(p2b.pos, defs, 1, 100);
        const auto b2b = build_theater_belief_state(p2b.pos, defs, p2b.battle, 0, vis);
        OepClusterDiagnostics d2b{};
        const auto plan_p2b = plan_oep_tactical_action(p2b.pos, defs, p2b.battle, 0, p2b.bounds, *lead, nullptr, vis, &b2b, &d2b);
        check(plan_p2b == base_plan && d2b == base_diag, "Test 10A P2b: Hidden unit type/city garrison leaked into OEP!");

        // P3: Mutate hidden enemy resources, morale_pressure, hidden installation/durability, and next_unit_identity!
        auto p3 = tb;
        p3.pos.countries[1].resources = {9999, 8888, 7777};
        p3.pos.countries[1].morale_pressure = 4;
        p3.pos.tiles[static_cast<std::size_t>(fog_city)].construction->durability = 15;
        p3.pos.tiles[static_cast<std::size_t>(fog_tile_b)].installation = 2;
        p3.pos.tiles[static_cast<std::size_t>(fog_tile_b)].installation_durability = 40;
        p3.pos.next_unit_identity += 999;
        const auto b3 = build_theater_belief_state(p3.pos, defs, p3.battle, 0, vis);
        OepClusterDiagnostics d3{};
        const auto plan_p3 = plan_oep_tactical_action(p3.pos, defs, p3.battle, 0, p3.bounds, *lead, nullptr, vis, &b3, &d3);
        check(plan_p3 == base_plan && d3 == base_diag, "Test 10A P3: Hidden country state / next_unit_identity leaked into OEP!");
    }

    // --- Part 10C: Sovereignty under delegated_turn (NEVER commands player_sector!) ---
    {
        const int w = 8, h = 5;
        auto tb = make_board(w, h, true);
        tb.pos.countries[0].ai_controlled = false; // Human nation!
        tb.pos.player_sector = 0;
        tb.pos.delegated_turn = true;
        for (int i = 0; i < w * h; ++i) {
            tb.pos.geographic_sectors[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((i / w < 2) ? 0 : 1);
        }

        const int human_art = idx(w, 2, 1);  // player_sector == 0 (MUST NEVER BE TOUCHED!)
        const int sister_inf = idx(w, 3, 2); // sister theater sector == 1 (adjacent to human_art AND enemy!)
        const int sister_art = idx(w, 2, 2); // sister theater sector == 1
        const int enemy_t = idx(w, 4, 2);

        change_territory_owner(tb.pos, human_art, 0);
        change_territory_owner(tb.pos, sister_inf, 0);
        change_territory_owner(tb.pos, sister_art, 0);
        change_territory_owner(tb.pos, enemy_t, 1);

        auto hu = make_unit(tb.pos, defs, 5, 100);
        hu.command_sector = 0; // player_sector!
        tb.pos.tiles[static_cast<std::size_t>(human_art)].unit = hu;

        auto si = make_unit(tb.pos, defs, 0, 100);
        si.command_sector = 1; // sister sector!
        tb.pos.tiles[static_cast<std::size_t>(sister_inf)].unit = si;

        auto sa = make_unit(tb.pos, defs, 3, 100);
        sa.command_sector = 1; // sister sector!
        tb.pos.tiles[static_cast<std::size_t>(sister_art)].unit = sa;

        tb.pos.tiles[static_cast<std::size_t>(enemy_t)].construction = ConstructionSnapshot{0, 3, -1, false, 0, 150, 50, 75};
        tb.pos.tiles[static_cast<std::size_t>(enemy_t)].unit = make_unit(tb.pos, defs, 0, 100);

        const auto tiers = classify_unit_tiers(tb.pos, defs, 0, tb.bounds);
        for (const auto& t : tiers) {
            check(t.tile != human_art, "Test 10C: classify_unit_tiers must NEVER include player_sector unit during delegated_turn!");
        }

        // Direct call on human_art must return nullopt!
        const AiUnitRequest bad_req{human_art, {AiCategory::wait, AiCategory::tactical_move, AiCategory::attack}};
        check(!plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, bad_req).has_value(),
              "Test 10C: OEP must refuse any lead_request inside player_sector during delegated_turn!");

        // Delegated sister-theater call must command ONLY sister-theater units (never human_art!).
        const auto lead = first_ai_unit(tb.pos, 0);
        check(lead.has_value() && lead->source != human_art, "Test 10C: first_ai_unit must pick sister unit");
        const auto plan = plan_oep_tactical_action(tb.pos, defs, tb.battle, 0, tb.bounds, *lead);
        check(plan.has_value() && plan->source != human_art && commands_unit(tb.pos, 0, plan->source),
              "Test 10C: Delegated OEP must command ONLY sister-theater units!");
    }
    std::cout << "[PASS] 10. test_fog_zero_leakage_zero_rng_and_sovereignty (P1/P2a/P2b/P3 bit-exact + 0 RNG + sovereignty)\n";
}

// =============================================================================
// TEST 11: Multi-Round Amphibious Invasion End-to-End (Deliverable 4)
// Coastal dry-land infantry on Island A + escort warship + defended 1-hex
// hostile port on Island B across a sea channel -> step advance_ai_tick across
// turns -> verify embark (Card 46), sea crossing, escort clear, & port capture!
// =============================================================================
void test_multi_round_amphibious_invasion_end_to_end(CombatDefinitions defs) {
    // Register Card 46 (embark transport) and minimal production cards/recruits so AI tick runs cleanly.
    for (int cid = 0; cid <= 36; ++cid) {
        defs.cards[cid] = CardDefinition{CardKind::recruit, 0, 0, 9999, 9999, 0};
    }
    for (int cid = 37; cid <= 40; ++cid) {
        defs.cards[cid] = CardDefinition{CardKind::fortress, 18 + (cid - 37), 0, 9999, 9999, 1};
    }
    for (int cid = 41; cid <= 43; ++cid) {
        defs.cards[cid] = CardDefinition{CardKind::installation, -1, 0, 9999, 9999, 0};
    }
    defs.cards[44] = CardDefinition{CardKind::special, -1, 0, 9999, 9999, 0};
    defs.cards[45] = CardDefinition{CardKind::special, -1, 0, 9999, 9999, 0};
    defs.cards[46] = CardDefinition{CardKind::special, -1, 0, 35, 10, 0};
    defs.capital_tax[0] = 20;
    defs.capital_tax[1] = 20;
    defs.construction_recruits[0] = {{}, {}, {}, {}, {}, {}};
    defs.construction_recruits[3] = {{}, {}, {}};

    const int w = 10, h = 5;
    auto tb = make_board(w, h, true);
    tb.battle.round = 1;
    tb.battle.command_centers = {idx(w, 0, 2)}; // Enable world_command theater planning!

    // Make columns 2..7 sea channel (6 hexes wide), Island A = cols 0..1, Island B = single defended port at (8,2)!
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int tid = idx(w, x, y);
            auto& cell = tb.pos.tiles[static_cast<std::size_t>(tid)];
            if (x >= 2 && x <= 7) {
                cell.terrain_id = 1;
                cell.movement_cost = 1;
                change_territory_owner(tb.pos, tid, std::nullopt);
            } else if (x >= 8) {
                if (x == 8 && y == 2) {
                    // 1-hex coastal island port with ZERO vacant adjacent dry land!
                    cell.terrain_id = 0;
                    cell.movement_cost = 2;
                    change_territory_owner(tb.pos, tid, 1);
                } else {
                    cell.terrain_id = 1;
                    cell.movement_cost = 1;
                    change_territory_owner(tb.pos, tid, std::nullopt);
                }
            } else {
                cell.terrain_id = 0;
                cell.movement_cost = 2;
                change_territory_owner(tb.pos, tid, 0);
            }
        }
    }

    const int island_a_city = idx(w, 0, 2);
    const int island_a_beach = idx(w, 1, 2);
    const int escort_start = idx(w, 2, 1);
    const int island_b_port = idx(w, 8, 2);

    tb.pos.tiles[static_cast<std::size_t>(island_a_city)].construction = ConstructionSnapshot{0, 2, 0, false, 0, 120, 60, 100};
    tb.pos.tiles[static_cast<std::size_t>(island_a_city)].objective = 1;
    tb.pos.tiles[static_cast<std::size_t>(island_b_port)].construction = ConstructionSnapshot{3, 1, 1, false, 0, 100, 50, 100};
    tb.pos.tiles[static_cast<std::size_t>(island_b_port)].objective = 1;

    // Country 0: home garrison in Island A's capital + dry-land coastal expedition infantry (transported == false!) + escort warship.
    auto home_garrison = make_unit(tb.pos, defs, 0, 100);
    home_garrison.movement = 0;
    home_garrison.behavior = 3; // hold home capital
    tb.pos.tiles[static_cast<std::size_t>(island_a_city)].unit = home_garrison;

    auto inf = make_unit(tb.pos, defs, 1, 100);
    inf.transported = false;
    const std::uint64_t inf_id = inf.identity;
    tb.pos.tiles[static_cast<std::size_t>(island_a_beach)].unit = inf;

    auto ship = make_unit(tb.pos, defs, 4, 100);
    change_territory_owner(tb.pos, escort_start, 0);
    tb.pos.tiles[static_cast<std::size_t>(escort_start)].unit = ship;

    tb.pos.countries[0].resources = {600, 300, 800};
    tb.pos.countries[0].sector_budgets[0] = {600, 300, 0};
    tb.pos.countries[0].transport_technology = 1;

    // Country 1: passive defending garrison on Island B's port (ai_controlled = false so battle_standing has human_total == 1
    // and begin_country_turn refreshes naturally every round; our test loop immediately ends Country 1's passive turn).
    tb.pos.countries[1].ai_controlled = false;
    auto def_garrison = make_unit(tb.pos, defs, 0, 95);
    def_garrison.movement = 0;
    def_garrison.behavior = 3; // hold city
    tb.pos.tiles[static_cast<std::size_t>(island_b_port)].unit = def_garrison;
    tb.pos.countries[1].resources = {0, 0, 100};
    tb.pos.countries[1].sector_budgets[0] = {0, 0, 0};

    tb.battle_rng.seed(1805);
    tb.platform_rng = PlatformRandom(1805u);
    tb.strategy_rng.seed(1805);

    BattleTurnCursor cursor{0, TurnPrompt::none};
    AiExecutionState exec{};
    bool saw_embark_card = false;
    bool saw_transport_at_sea = false;
    bool captured_island_b = false;

    for (int step = 0; step < 300 && tb.battle.round <= 12 && !captured_island_b; ++step) {
        if (cursor.prompt != TurnPrompt::none) {
            (void)acknowledge_turn_prompt(tb.pos, defs, tb.battle, cursor, tb.battle_rng);
            continue;
        }
        if (cursor.current_country == 1) {
            (void)advance_battle_turn(tb.pos, defs, tb.battle, cursor, tb.battle_rng, &tb.strategy_rng);
            continue;
        }
        if (exec.submitted) {
            const auto settled = settle_ai_command(tb.pos, defs, tb.battle, cursor, tb.hq, exec,
                                                   tb.battle_rng, tb.platform_rng);
            if (settled.command.country == 0 && settled.command.kind == AiCommandKind::card &&
                settled.command.card == 46) {
                saw_embark_card = true;
            }
        } else {
            (void)advance_ai_tick(tb.pos, defs, tb.battle, cursor, tb.hq, exec, tb.bounds,
                                  tb.battle_rng, tb.platform_rng, false, AiPolicy::enhanced, &tb.strategy_rng);
        }
        // Check if our infantry embarked onto sea and/or captured Island B's port.
        for (int t = 0; t < w * h; ++t) {
            const auto& cell = tb.pos.tiles[static_cast<std::size_t>(t)];
            if (cell.unit && cell.unit->identity == inf_id && cell.terrain_id == 1) {
                saw_transport_at_sea = true;
            }
        }
        if (tb.pos.tiles[static_cast<std::size_t>(island_b_port)].country == 0) {
            captured_island_b = true;
        }
    }

    check(saw_embark_card, "Test 11: Coastal land infantry must embark via Card 46 for overseas expedition!");
    check(saw_transport_at_sea, "Test 11: Embarked infantry must cross the sea channel toward Island B!");
    check(captured_island_b, "Test 11: Amphibious task force must clear & capture Island B's defended port!");
    std::cout << "[PASS] 11. test_multi_round_amphibious_invasion_end_to_end (embark -> sea cross -> escort clear -> port capture)\n";
}

void test_directive_and_commander_counterfactuals(CombatDefinitions defs) {
    // An exposed corps can take the forward town, reopen a plain corridor, or fall back.
    // The sector commander is spent and off the target hex. Only his appointment carries personality.
    constexpr int source = 21, town = 22, corridor = 31, enemy = 23, rear = 20, headquarters = 2;
    auto tb = make_board(9, 5, true);
    auto& board = tb.pos;
    change_territory_owner(board, corridor, 1);
    board.tiles[source].unit = make_unit(board, defs, 0, 45);
    board.tiles[enemy].unit = make_unit(board, defs, 1, 85);
    board.tiles[town].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    board.tiles[rear].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    auto& officer = board.tiles[headquarters].unit.emplace(make_unit(board, defs, 0, 100));
    officer.movement = 0;
    officer.attack_blocked = true;
    auto& cmd = officer.commander.emplace();
    cmd.definition_id = 73;
    cmd.items = {-1, -1};
    cmd.traits = CommanderTraits{};
    defs.commanders[cmd.definition_id] = {};
    auto& directive = board.countries.at(0).theater_directives[0];
    directive.sector = 0;
    directive.target = corridor;
    directive.lead_commander_id = cmd.definition_id;
    const auto lead = first_ai_unit(board, 0);
    check(lead && lead->source == source, "Only the exposed corps should have a turn");
    const auto choose = [&](FrontMission mission) {
        directive.mission = mission;
        const auto order = directive_front_order(board, defs, 0, *board.tiles[source].unit);
        check(order && order->target == directive.target, "Live directive did not reach the responding corps");
        OepClusterDiagnostics diag;
        const auto plan = plan_oep_tactical_action(board, defs, tb.battle, 0, tb.bounds, *lead,
                                                   &*order, {}, nullptr, &diag);
        check(plan && plan->source == source && diag.used_flexible_horizon, "Expected a two-turn tactical choice");
        return *plan;
    };
    const auto advance = choose(FrontMission::advance);
    const auto regroup = choose(FrontMission::regroup);
    const auto restore = choose(FrontMission::restore_supply);
    check(advance.intermediate == town && restore.intermediate == corridor &&
              board.grid.distance(regroup.intermediate, enemy) > board.grid.distance(source, enemy) &&
              board.tiles[regroup.intermediate].country == 0,
          "Changing only mission must trade an opportunistic town for rear depth or the exact supply corridor");
    directive.assigned_reserves = {board.tiles[source].unit->identity};
    const auto surge = choose(FrontMission::advance);
    check(surge.intermediate == corridor, "An explicitly committed corps must complete its theater objective");
    auto secured = tb;
    apply_plan(secured, defs, 0, surge);
    check(secured.pos.tiles[corridor].country == 0 &&
              secured.pos.tiles[corridor].unit->identity == board.tiles[source].unit->identity,
          "Committed movement must transfer control of the corridor in the authoritative game");

    directive.assigned_reserves.clear();
    directive.target = town;
    board.tiles[corridor].unit = make_unit(board, defs, 0, 25);
    board.tiles[enemy].unit->strength = 45;
    cmd.traits->risk_appetite = 2;
    cmd.traits->retreat_threshold = -2;
    const auto assault = choose(FrontMission::advance);
    cmd.traits->risk_appetite = -2;
    cmd.traits->retreat_threshold = 2;
    const auto preserve = choose(FrontMission::advance);
    check(assault.kind == AiPlanKind::move_attack && assault.intermediate == town && assault.destination == corridor &&
              preserve.kind == AiPlanKind::move_or_wait && board.tiles[preserve.intermediate].country == 0,
          "Changing only the appointed officer's personality must change the corps' assault into preservation");
    auto battle = tb;
    apply_plan(battle, defs, 0, assault);
    check(battle.pos.tiles[town].country == 0, "Bold commander's assault must capture the forward town");
}

void test_open_water_objective_unseen_ship_fog_invariance(const CombatDefinitions& defs) {
    // Wave 10 (P1-1): Both small-map (<=4096) and large-map (>4096) tactical scans MUST NEVER
    // read raw open-sea `tile.country` on an unobserved open-water `objective == 1` tile.
    for (const auto& [w, h] : {std::pair{16, 6}, std::pair{80, 56}}) {
        auto tb = make_board(w, h, true);
        auto& a = tb.pos;
        const int mid = w / 2;
        const int lead_t = idx(w, mid - 6, 2);
        const int peer_t = idx(w, mid - 3, 2);
        const int vis_foe_t = idx(w, mid, 2);
        // peer_t has sight radius 4 (reaches mid+1); sea_obj_b at mid+2 is dist 5 (unseen, inside OEP tier radius <=5!)
        // and sea_obj_a at mid+6 is dist 9 (unseen, outside tier radius).
        const int sea_obj_b = idx(w, mid + 2, 2);
        const int sea_obj_a = idx(w, mid + 6, 2);
        for (int t : {sea_obj_a, sea_obj_b}) {
            auto& cell = a.tiles[static_cast<std::size_t>(t)];
            cell.terrain_id = 1;
            cell.objective = 1;
            cell.country.reset();
            auto& ord1 = a.countries.at(1).territory_order;
            ord1.erase(std::remove(ord1.begin(), ord1.end(), t), ord1.end());
        }
        a.tiles[static_cast<std::size_t>(lead_t)].unit = make_unit(a, defs, 0, 100);
        a.tiles[static_cast<std::size_t>(peer_t)].unit = make_unit(a, defs, 0, 100);
        a.tiles[static_cast<std::size_t>(vis_foe_t)].unit = make_unit(a, defs, 0, 90);
        a.tiles[static_cast<std::size_t>(vis_foe_t)].country = 1;
        set_unit_territory_order(a, 0, {lead_t, peer_t});

        auto b = a;
        a.tiles[static_cast<std::size_t>(sea_obj_a)].unit = make_unit(a, defs, 3, 120);
        a.tiles[static_cast<std::size_t>(sea_obj_a)].country = 1;
        a.countries.at(1).territory_order.push_back(sea_obj_a);

        b.tiles[static_cast<std::size_t>(sea_obj_b)].unit = make_unit(b, defs, 3, 120);
        b.tiles[static_cast<std::size_t>(sea_obj_b)].country = 1;
        b.countries.at(1).territory_order.push_back(sea_obj_b);

        const auto vis_a = compute_theater_visibility(a, defs, 0);
        const auto vis_b = compute_theater_visibility(b, defs, 0);
        check(vis_a == vis_b && vis_a[static_cast<std::size_t>(sea_obj_a)] == 0 &&
                  vis_a[static_cast<std::size_t>(sea_obj_b)] == 0,
              "Open-water objective hexes must be strictly unobserved in both boards");

        const auto lead_a = first_ai_unit(a, 0);
        const auto lead_b = first_ai_unit(b, 0);
        check(lead_a.has_value() && lead_b.has_value(), "Expected ready unit");
        const auto plan_a = plan_oep_tactical_action(a, defs, tb.battle, 0, tb.bounds, *lead_a, nullptr, vis_a);
        const auto plan_b = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, *lead_b, nullptr, vis_b);
        check(plan_a.has_value() == plan_b.has_value(), "Unseen open-water ship must not flip OEP plan presence");
        if (plan_a && plan_b) {
            check(plan_a->source == plan_b->source && plan_a->kind == plan_b->kind &&
                      plan_a->intermediate == plan_b->intermediate && plan_a->destination == plan_b->destination,
                  "Unseen open-water ship on objective hex must not alter OEP planned order");
        }
    }
}
} // namespace

int main() {
    const auto defs = make_defs();
    int failed = 0;
    auto run = [&](const char* name, auto fn) {
        try {
            fn();
        } catch (const std::exception& e) {
            std::cerr << "[FAIL] " << name << ": " << e.what() << '\n';
            ++failed;
        }
    };
    run("test_oep_distinct_replies", [&] { test_oep_distinct_replies(defs); });
    if (CandidateDecision::built)
        run("test_oep_shared_refill_budget", [&] { test_oep_shared_refill_budget(defs); });
    run("test_static_blocker_detour", [&] { test_static_blocker_detour(defs); });
    run("test_vacancy_pressure", [&] { test_vacancy_pressure(defs); });
    if (CandidateDecision::built) run("test_shared_retreat_landing", [&] { test_shared_retreat_landing(defs); });
    if (CandidateDecision::built) run("test_rollout_movement_order", [&] { test_rollout_movement_order(defs); });
    if (CandidateDecision::built) run("test_single_unit_budget", [&] { test_single_unit_budget(defs); });
    if (CandidateDecision::built) run("test_movement_without_a_strike", [&] { test_movement_without_a_strike(defs); });
    if (CandidateDecision::built) run("test_parent_feedback", [&] { test_parent_feedback(defs); });
    run("test_blocked_openers", [&] { test_blocked_openers(); });
    run("test_parent_coverage", [&] { test_parent_coverage(); });
    run("test_parent_ranking_is_local", [&] { test_parent_ranking_is_local(); });
    run("test_oep_evaluation_identity", [&] { test_oep_evaluation_identity(); });
    run("test_counterattack_skill_direction", [&] { test_counterattack_skill_direction(defs); });
    if (CandidateDecision::built) run("test_passage", [&] { test_passage(defs); });
    if (CandidateDecision::built) run("test_station_settlement", [&] { test_station_settlement(defs); });
    if (CandidateDecision::built) run("test_guest_station_score", [&] { test_guest_station_score(defs); });
    if (CandidateDecision::built) run("test_blitz_entry", [&] { test_blitz_entry(defs); });
    if (CandidateDecision::built) run("test_entry_bound", test_entry_bound);
    if (CandidateDecision::built) run("test_reserved_move", [&] { test_reserved_move(defs); });
    if (CandidateDecision::built) run("test_clear_then_blitz", [&] { test_clear_then_blitz(defs); });
    if (CandidateDecision::built) run("test_completed_horizon_retention", [&] { test_completed_horizon_retention(defs); });
    if (CandidateDecision::built) run("test_projected_support", [&] { test_projected_support(defs); });
    run("test_route_supply", [&] { test_route_supply(defs); });
    run("test_first_ply_supply", [&] { test_first_ply_supply(defs); });
    run("test_theater_reset_phase", [&] { test_theater_reset_phase(defs); });
    run("test_conditional_turn_refresh", [&] { test_conditional_turn_refresh(defs); });
    run("test_rebuild_local_view", [&] { test_rebuild_local_view(defs); });
    if (CandidateDecision::built) run("test_local_arrival", [&] { test_local_arrival(defs); });
    if (CandidateDecision::built) run("test_local_affiliations", [&] { test_local_affiliations(defs); });
    if (CandidateDecision::built) run("test_spent_defender_survives_only_if_not_killed", [&] {
        test_spent_defender_survives_only_if_not_killed(defs);
    });
    if (CandidateDecision::built) run("test_moving_flank_support", [&] { test_moving_flank_support(defs); });
    run("test_opponent_turn_order", [&] { test_opponent_turn_order(defs); });
    run("test_peer_order_endpoint", [&] { test_peer_order_endpoint(defs); });
    run("test_local_movement_costs", [&] { test_local_movement_costs(defs); });
    run("test_omitted_visible_foe", [&] { test_omitted_visible_foe(defs); });
    run("1. test_three_unit_combined_arms_city_capture", [&] { test_three_unit_combined_arms_city_capture(defs); });
    run("2. test_pincer_envelopment_before_assault", [&] { test_pincer_envelopment_before_assault(defs); });
    run("3. test_cavalry_blitz_kill_and_occupy", [&] { test_cavalry_blitz_kill_and_occupy(defs); });
    run("4. test_tile_unblock_and_swap_choreography", [&] { test_tile_unblock_and_swap_choreography(defs); });
    run("5. test_amphibious_escort_clear_and_transport_capture", [&] { test_amphibious_escort_clear_and_transport_capture(defs); });
    run("6. test_ply2_avoids_suicidal_city_capture_and_saves_artillery", [&] { test_ply2_avoids_suicidal_city_capture_and_saves_artillery(defs); });
    run("7. test_ply3_two_turn_siege_breach_then_storm", [&] { test_ply3_two_turn_siege_breach_then_storm(defs); });
    run("8. test_ply2_supply_and_encirclement_avoidance", [&] { test_ply2_supply_and_encirclement_avoidance(defs); });
    run("9. test_a3n_asymmetric_tiering_and_speedup", [&] { test_a3n_asymmetric_tiering_and_speedup(defs); });
    run("10. test_fog_zero_leakage_zero_rng_and_sovereignty", [&] { test_fog_zero_leakage_zero_rng_and_sovereignty(defs); });
    run("11. test_multi_round_amphibious_invasion_end_to_end", [&] { test_multi_round_amphibious_invasion_end_to_end(defs); });
    run("12. directive and commander counterfactuals", [&] { test_directive_and_commander_counterfactuals(defs); });
    run("13. committed combined-arms objective", [&] { test_three_unit_combined_arms_city_capture(defs, true); });
    run("14. open-water objective unseen ship fog invariance", [&] { test_open_water_objective_unseen_ship_fog_invariance(defs); });
    if (failed > 0) {
        std::cerr << "\n" << failed << " test(s) FAILED.\n";
        return 1;
    }
    std::cout << "\nAll OEP tactical tests passed.\n";
    return 0;
}
