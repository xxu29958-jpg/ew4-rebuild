#include "operator_fixture.hpp"
#include "guarded_entry.hpp"
#include <sstream>
#include "rules/theater_joint_internal.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/operator_receipt.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/fortification_mechanics.hpp"
#include <array>
#include <filesystem>
#include <fstream>

namespace {
using namespace operator_test;
void projection() {
    Fixture f;
    auto c=can_complete_second_echelon_entry(ForecastEntry{f.view(),9},f.intent,17);
    expect(c && c.eta_if_clear==1 && c.reserve_id==f.intent.reserve && c.path==std::vector<int>{15,16,17},
           "forecast path 15->16->17");
    expect(!can_complete_second_echelon_entry(ForecastEntry{f.view(),9},f.intent,9),"vanguard's new position occupied");
    f.bind();
    expect(!can_complete_second_echelon_entry(SettledEntry{f.view()},f.intent,17),"unsettled target");
    Fixture settled;
    settled.cleared();
    const auto verify=[&] { return can_complete_second_echelon_entry(SettledEntry{settled.view()},settled.intent,17); };
    expect(static_cast<bool>(verify()),"settled open");
    auto blocker=*settled.g.position.tiles[34].unit;
    settled.g.position.tiles[16].unit=blocker;
    settled.g.position.tiles[16].guest_country=1;
    expect(!verify(),"middle enemy invalidates witness");
    settled.g.position.tiles[16].guest_country.reset();
    expect(!verify(),"specifically vacated approach still occupied");
    auto ordinary=query_movement(settled.g.position,settled.defs,15,{0,true,-1,settled.vis});
    expect(std::ranges::find(ordinary.destinations,17)!=ordinary.destinations.end(),"ordinary friendly transit allowed");
}
void movement() {
    Fixture f; f.cleared(); auto& board=f.g.position;
    const auto check=[&] { return can_complete_second_echelon_entry(SettledEntry{f.view()},f.intent,17); };
    auto& e=*board.tiles[15].unit;
    expect(check().remaining==0,"ordinary two edges");
    e.definition_index=2;
    expect(static_cast<bool>(check()),"mobile artillery can enter");
    e.movement=0; expect(!check(),"spent army");
    e.movement=2; expect(!check(),"no second overbudget edge");
    e.movement=1;
    auto reach=query_movement(board,f.defs,15,{0,true,-1,f.vis});
    expect(reach.path_to(16)==std::vector<int>{15,16} && reach.path_to(17).empty(),"first edge exception");
    e.movement=4;
    board.tiles[16].river_edges=1U<<3;
    expect(!check(),"unbridged river consumes whole current budget");
    board.tiles[16].bridge_edges[1]=1U<<3;
    expect(static_cast<bool>(check()),"bridge restores second step");
    board.tiles[17].installation=0;
    for(auto [dur,extra] : std::array<std::pair<int,int>,4>{{{29,0},{30,1},{69,1},{70,3}}}) {
        board.tiles[17].installation_durability=dur;
        e.movement=4+extra;
        auto proof=check();
        expect(proof && proof.remaining==0,"fort cost threshold");
        --e.movement; expect(!check(),"insufficient fort budget");
    }
    board.tiles[17].installation.reset();
    e.movement=4; e.morale=-3; expect(!check(),"panic"); e.morale=0;
    board.tiles[16].terrain_id=1; board.tiles[16].sea_blocked_edges=63;
    expect(!check(),"sea barrier"); e.transported=true; expect(!check(),"blocked sea edge with transport");
}
void transport_on_land() {
    for (int slot : {15, 16}) {
        Fixture f(false, false);
        auto& b = f.g.position;
        b.tiles[slot].unit->transported = true;
        const auto forecast = [&] {
            return can_complete_second_echelon_entry(ForecastEntry{f.view(), 9}, f.intent, 17);
        };
        const auto proof = forecast();
        expect(proof && proof.remaining == 0 && proof.path == std::vector<int>{15, 16, 17},
               "transport capability on land removed an executable opening");
        b.tiles[slot].terrain_id = 1;
        expect(!forecast(), "a role at sea proposed a land opening");
    }
    Fixture f(false, false);
    f.cleared();
    auto& b = f.g.position;
    auto& e = b.tiles[15];
    e.unit->transported = true;
    const auto verify = [&] {
        return can_complete_second_echelon_entry(SettledEntry{f.view()}, f.intent, 17);
    };
    const auto reach = query_movement(b, f.defs, 15, {0, true, -1, f.vis});
    const auto proof = verify();
    expect(proof && proof.remaining == 0 && proof.path == reach.path_to(17),
           "settled reserve lost its legal land march");
    e.terrain_id = 1;
    expect(verify().failure == EntryFailure::immobile, "reserve at sea");
    e.terrain_id = 0;
    b.tiles[16].terrain_id = 1;
    expect(!verify(), "domain change borrowed a second movement budget");
    b.tiles[16].terrain_id = 0;
    b.tiles[9].unit->transported = true;
    b.tiles[9].terrain_id = 1;
    expect(!verify(), "an opening from sea credited the land vanguard");
    b.tiles[9].terrain_id = 0;
    auto game = cold(f.g, f.defs);
    auto r = tick(game, f.defs, false);
    expect(r.plan && r.plan->entry_guard && game.ai.submitted, "unprotected reserve after reload");
    auto resumed = cold(game, f.defs);
    const auto cmd = settle(resumed, f.defs);
    const auto& moved = std::get<MovementResult>(cmd.action);
    expect(moved.status == MovementStatus::applied && moved.path == proof.path &&
               resumed.position.tiles[17].unit && resumed.position.tiles[17].unit->identity == f.intent.reserve,
           "entry path or identity changed at settlement");

    Fixture cav(true, false);
    cav.bind();
    auto& board = cav.g.position;
    board.tiles[16].unit->transported = true;
    board.tiles[17].unit->strength = 1;
    cav.g.ai.submitted = AiCommand{AiCommandKind::attack, 0, -1, 16, 17, 0, false};
    const auto hit = settle(cav.g, cav.defs);
    expect(std::get<AttackResult>(hit.action).status == AttackStatus::applied && !board.tiles[17].unit,
           "expected an opening for the stationary cavalry");
    const auto follow = [&] { return plan_surge_continuation(cav.view(), cav.g.bounds, nullptr); };
    const auto plan = follow();
    expect(plan && plan->source == 16 && plan->intermediate == 17 && !plan->entry_guard,
           "transport capability stopped a stationary cavalry follow-through");
    board.tiles[16].terrain_id = 1;
    expect(!follow(), "cavalry at sea attempted a land follow-through");
}
void shot() {
    Fixture f; f.bind();
    auto& board=f.g.position;
    auto i=f.intent; i.reserve=i.prep; i.prep=0;
    board.tiles[9].active=false;
    expect(attack_range_allows(board,f.defs,3,3,17),"ranged control");
    theater_search::ReachabilityCache cache(board,f.defs,f.vis,4);
    const auto route=cache.route_attack(3,17);
    expect(route.turns==1 && route.tiles==std::vector<int>{3},"in-place ETA=1 baseline");
    expect(!can_complete_second_echelon_entry(ForecastEntry{f.view(),9},i,17),"ranged readiness is not entry");
    board.tiles[3].terrain_id=1; board.tiles[3].unit->definition_index=3;
    expect(attack_range_allows(board,f.defs,3,3,17),"naval shot");
    expect(!can_complete_second_echelon_entry(ForecastEntry{f.view(),9},i,17),"naval dry city");
    Fixture settled; settled.cleared();
    settled.g.position.tiles[15].unit->behavior=3;
    expect(!can_complete_second_echelon_entry(SettledEntry{settled.view()},settled.intent,17),"stationary");
}
void departure_ledger() {
    Fixture f(false, true);
    f.bind();
    auto& nation = f.g.position.countries.at(0);
    auto& prior = nation.theater_directives.at(0);
    prior.assigned_reserves = {f.intent.prep};
    prior.reserve_departures[f.intent.prep] = 3;
    nation.front.reserve_unit = f.intent.prep;
    JointCandidate base;
    base.directives = {prior};
    const std::vector<theater_search::ReserveUnit> pool{
        {16, f.intent.vanguard, 0, ArmyCategory::infantry, 100, 4},
        {15, f.intent.reserve, 0, ArmyCategory::infantry, 100, 4},
        {3, f.intent.prep, 0, ArmyCategory::artillery, 100, 4}};
    const auto u = theater_joint_detail::propose_joint_surge(f.view(), {base}, pool);
    expect(u && u->surge && !u->surge->prep && base.directives.front() == prior,
           "replacement must leave the old assignment and its departure intact");
    const auto recheck = evaluate_theater_joint_candidates(f.g.position, f.defs, f.g.battle, 0, {*u}, 0);
    expect(u->directives.front().reserve_departures.empty() && recheck.chosen(),
           "fresh roles cannot inherit a dropped formation's departure");
    commit_theater_joint_candidate(f.g.position, f.defs, f.g.battle, 0, recheck, &*u);
    expect(selected_surge(f.view()) == u->surge, "accepted replacement must still bind after commit");
    cold(f.g, f.defs);
}

void prior_departure() {
    Fixture f(false, false);
    auto& b = f.g.position;
    const auto trace = evaluate_theater_joint_tree(b, f.defs, f.g.battle, 0);
    const auto u = std::ranges::find_if(trace.candidates, [&](const auto& c) {
        return c.feasible && c.surge == f.intent;
    });
    expect(u != trace.candidates.end(), "two-role control");
    f.bind();
    auto& nation = b.countries.at(0);
    auto& departed = nation.theater_directives.at(0).reserve_departures;
    auto reject = [&] {
        const auto before = f.g;
        const auto one = evaluate_theater_joint_candidates(b, f.defs, f.g.battle, 0, {*u}, 0);
        const auto batch = evaluate_theater_joint_batch(b, f.defs, f.g.battle, 0, false, {{{*u}, 0}});
        expect(!one.chosen() && !one.nodes_evaluated && !batch.supplied.at(0).chosen() &&
               !batch.supplied[0].nodes_evaluated, "unavailable reserve consumed a search slot");
        commit_theater_joint_candidate(b, f.defs, f.g.battle, 0, {}, &*u);
        expect(f.g == before, "external proposal overrode a live commitment");
    };
    for (auto id : {f.intent.reserve, f.intent.vanguard}) {
        departed[id] = 9;
        reject();
        departed.clear();
    }
    nation.front.expedition_transport = f.intent.reserve;
    reject();
    nation.front.expedition_transport = 0;
    const auto control = evaluate_theater_joint_candidates(b, f.defs, f.g.battle, 0, {*u}, 0);
    expect(control.chosen() && control.nodes_evaluated > 0, "unmoved renewal should still be allowed");
}

void coastal_surge_roles() {
    if (!CandidateDecision::built) return;
    const CandidateDecision enabled(0, true);
    for (bool spare : {false, true}) {
        Fixture f(false, false);
        auto& b = f.g.position;
        auto& n = b.countries.at(0);
        auto& sea = b.tiles[18];
        sea.active = true;
        sea.terrain_id = 1;
        sea.movement_cost = 1;
        sea.country = 0;
        n.territory_order.push_back(18);
        sea.unit = b.tiles[15].unit;
        sea.unit->identity = allocate_unit_identity(b);
        sea.unit->definition_index = 3;
        n.transport_technology = 1;
        n.front.target = 17;
        n.front.sector = 0;
        n.front.mission = FrontMission::advance;
        n.front.expedition_ship = sea.unit->identity;
        if (spare) {
            b.tiles[3].unit = b.tiles[15].unit;
            b.tiles[3].unit->identity = allocate_unit_identity(b);
        }
        const auto trace = evaluate_theater_joint_tree(b, f.defs, f.g.battle, 0);
        const auto u = std::ranges::find_if(trace.candidates, [&](const auto& c) {
            return c.feasible && c.surge == f.intent;
        });
        expect(u != trace.candidates.end(), "missing coastal surge proposal");
        commit_theater_joint_candidate(b, f.defs, f.g.battle, 0, {}, &*u);
        expect(n.front.reserve_unit == f.intent.reserve && n.front.expedition_ship == sea.unit->identity,
               "lost surge binding or independent escort");
        const auto transport = spare ? b.tiles[3].unit->identity : 0;
        const auto order = directive_front_order(b, f.defs, 0, *b.tiles[16].unit);
        expect(n.front.expedition_transport == transport && order && order->expedition_transport == transport,
               "expedition reassigned a committed surge role");
        const auto restored = cold(f.g, f.defs);
        expect(restored.position.countries.at(0).front == n.front, "coastal roles changed after reload");
    }
}

void authority() {
    coastal_surge_roles();
    prior_departure();
    departure_ledger();
    Fixture f; f.bind();
    auto& b=f.g.position;
    auto forecast=[&] { return can_complete_second_echelon_entry(ForecastEntry{f.view(),9},f.intent,17); };
    const auto initial=f.bytes();
    expect(forecast() && forecast() && initial==f.bytes(),"two independent private choices");
    f.intent.prep=f.intent.reserve; expect(!forecast(),"duplicated role"); f.intent.prep=b.tiles[3].unit->identity;
    b.countries[0].theater_directives[1].assigned_reserves={f.intent.reserve};
    expect(!forecast(),"cross-directive commitment"); b.countries[0].theater_directives.erase(1);
    b.countries[0].ai_controlled=false; expect(!forecast(),"player sovereignty");
    b.delegated_turn=true; expect(!forecast(),"delegation protects player sector");
    b.delegated_turn=false; b.countries[0].ai_controlled=true; b.tiles[15].guest_country=1;
    expect(!forecast(),"foreign guest"); b.tiles[15].guest_country.reset();
    expect(static_cast<bool>(forecast()),"rights restored");
}
void purity(bool swap) {
    for(unsigned mask=0;mask<4;++mask) {
        Fixture a; a.bind(); a.defs.ai_ablation.operator_trial={0,mask};
        auto before=a.bytes();
        auto collect=[&](Fixture& f) {
            const auto& b=f.g.position;
            auto belief=build_theater_belief_state(b,f.defs,f.g.battle,0,f.vis);
            const auto r=evaluate_theater_joint_tree(b,f.defs,f.g.battle,0);
            OepClusterDiagnostics diag{};
            auto plan=plan_oep_tactical_action(b,f.defs,f.g.battle,0,f.g.bounds,{16,{AiCategory::attack}},
                                               &b.countries.at(0).front,f.vis,&belief,&diag);
            auto forecast=can_complete_second_echelon_entry(ForecastEntry{f.view(),9},f.intent,17);
            auto ctx=cluster(f,belief);
            return std::tuple{r.candidates,r.chosen_candidate_id,plan,diag,forecast.path,ctx.root_potential.potential};
        };
        auto one=collect(a);
        expect(one==collect(a) && a.bytes()==before,"queries changed state, RNG or outputs");
        if (!swap) continue;
        Fixture b=a;
        expect(!a.vis[34],"dark control tile");
        auto shadow=a;
        auto& dark=shadow.g.position.tiles[34];
        dark.terrain_id=1;
        // Both boards have the same public coast, countries and visibility.
        shadow.g.position.countries.emplace(2,shadow.g.position.countries.at(1));
        shadow.g.position.countries.at(2).territory_order.clear();
        auto before_swap=collect(shadow);
        dark.unit->definition_index=3;
        dark.unit->strength=1;
        set_guest_country(shadow.g.position,34,2);
        expect(collect(shadow)==before_swap,"dark guest or naval class changed decision");
        b.g.position.tiles[34].unit.reset();
        b.g.position.tiles[34].installation=2; b.g.position.tiles[34].installation_durability=1;
        b.g.position.next_unit_identity+=240;
        expect(collect(b)==one,"dark swap changed decisions");
        // Visible reoccupation/terrain barrier must change a real physical certificate.
        if (mask&1U) {
            b.g.position.tiles[16].terrain_id=1;
            expect(std::get<4>(collect(b))!=std::get<4>(one),"visible control");
        }
    }
}
void direct_capture() {
    for(unsigned mask : {0U,1U}) {
        for(bool artillery:{false,true}) {
            Fixture assault(false,artillery);
            auto& b=assault.g.position;
            b.tiles[15].unit.reset();
            if (artillery) b.tiles[17].unit.reset();
            else b.tiles[17].unit->strength=1;
            assault.defs.ai_ablation.operator_trial={0,mask};
            auto trace=apply_theater_joint_plan(b,assault.defs,assault.g.battle,0);
            expect(std::ranges::none_of(trace.candidates,[](const auto& c){return c.surge.has_value();}),"one-mover/empty objectives");
            for(int k=0;k<3 && (artillery?b.tiles[17].country!=0:bool(b.tiles[17].unit));++k) {
                (void)tick(assault.g,assault.defs,true);
            }
            if (artillery)
                expect(b.tiles[17].country==0 && b.tiles[17].unit && b.tiles[17].unit->identity==assault.intent.vanguard,
                       "available battery must preserve direct infantry capture");
            else expect(!b.tiles[17].unit || b.tiles[17].unit->identity==assault.intent.vanguard,
                        "one-unit breach without preparation");
        }
        Fixture f(false,false);
        auto& b=f.g.position;
        b.tiles[17].unit.reset(); b.tiles[15].unit.reset();
        f.defs.ai_ablation.operator_trial={0,mask};
        auto trace=apply_theater_joint_plan(b,f.defs,f.g.battle,0);
        expect(std::ranges::none_of(trace.candidates,[](const auto& c){return c.surge.has_value();}),"missing second echelon");
        auto r=tick(f.g,f.defs,true);
        expect(r.plan && r.plan->kind==AiPlanKind::move_or_wait && r.plan->source==16 && r.plan->intermediate==17 &&
               r.action && b.tiles[17].unit && b.tiles[17].unit->identity==f.intent.vanguard &&
               b.tiles[17].country==0,"unassisted direct capture");
    }
}
std::filesystem::path checkpoint_dir;
void store_checkpoint(const std::string& label,const runtime::GameState& g,const CombatDefinitions& d) {
    if (checkpoint_dir.empty()) return;
    const auto bytes=persistence::encode_game_save(g,1,d);
    std::ofstream out(checkpoint_dir/(label+".ew4save"), std::ios::binary);
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
}
void surge_selection_receipt() {
    for (const bool cavalry : {false, true}) for (const bool prep : {false, true}) {
        Fixture f(cavalry, true);
        if (!prep) f.intent.prep = 0;
        f.bind();
        const auto belief = build_theater_belief_state(f.g.position, f.defs, f.g.battle, 0, f.vis);
        const auto ctx = cluster(f, belief);
        const auto& s = ctx.surge;
        OepGenome g{};
        expect(make_surge_seed(ctx, g) && (s.prep >= 0) == prep && (s.blitz > 0) == cavalry &&
               retains_surge_sequence(ctx, g), "bound plan should be observed");
        // An ordinary shot exists only in the first diversity slot. Slot 9
        // duplicates a protected hold. Preserve both the shot and the hold.
        auto shot = g;
        shot.action_idx[s.reserve] = 0;
        auto hold = shot;
        hold.action_idx.fill(0);
        hold.blitz_idx.fill(0);
        std::array<OepGenome, 10> pool;
        pool.fill(hold);
        pool[8] = shot;
        const auto key = [&](const auto& row) { return evaluation_key(ctx, row, OepIdentity::genome); };
        expect(place_surge_seed(ctx, std::span(pool).first(8)) < 0 &&
                   std::all_of(pool.begin(), pool.begin() + 8, [&](const auto& r) { return key(r) == key(hold); }),
               "small populations must not sacrifice protected seeds");
        expect(place_surge_seed(ctx, pool) == 9 && key(pool[8]) == key(shot) && key(pool[9]) == key(g),
               "duplicate hold displaced a unique ordinary shot");
        expect(place_surge_seed(ctx, pool) == 9 && key(pool[8]) == key(shot),
               "an existing surge seed must not displace another plan");
        expect(place_surge_seed(ctx, std::span(pool).first(9)) == 8 && key(pool[8]) == key(g),
               "one available diversity slot should still admit a distinct seed");
        expect(key(pool[0]) == key(hold) && key(pool[6]) == key(hold) && key(pool[7]) == key(hold),
               "greedy, hold and siege hold have fixed slots");
        expect(std::any_of(pool.begin() + 1, pool.begin() + 6, [&](const auto& r) { return key(r) == key(shot); }),
               "a duplicate opening profile displaced a distinct ordinary plan");
        auto changed = g;
        std::swap(changed.order[prep ? 1 : 0], changed.order[prep ? 2 : 1]);
        expect(!retains_surge_sequence(ctx, changed), "reserve ordered before opening");
        changed = g;
        changed.action_idx[s.vanguard] = 0;
        expect(!retains_surge_sequence(ctx, changed), "entry slot alone counted as full plan");
        if (cavalry) {
            changed = g;
            changed.blitz_idx[s.vanguard] = 0;
            expect(!retains_surge_sequence(ctx, changed), "missing cavalry occupation");
        }
        changed = g;
        if (prep) {
            std::swap(changed.order[0], changed.order[1]);
            expect(!retains_surge_sequence(ctx, changed), "late preparation");
            changed = g;
            changed.action_idx[s.prep] = 0;
            expect(!retains_surge_sequence(ctx, changed), "missing preparation");
        } else {
            std::swap(changed.order[1], changed.order[2]);
            expect(retains_surge_sequence(ctx, changed), "unrelated slot broke role order");
        }
    }
}
void optional_preparation() {
    CandidateDecision enabled(0, true);
    JointSearchConfig cfg{};
    cfg.max_node_budget = 96;
    for (const int behavior : {3, 0, 4}) for (const int march : {4, 0}) {
        Fixture f;
        auto& board = f.g.position;
        auto& support = *board.tiles[3].unit;
        support.behavior = behavior;
        support.movement = f.defs.armies[2].movement = march;
        auto& trial = f.defs.ai_ablation.operator_trial;
        trial.coord_handoff_stationary_reserve_guard = true;
        trial.coord_handoff_reserve_eligibility = true;
        const auto run = [&] { return evaluate_theater_joint_tree(board, f.defs, f.g.battle, 0, cfg); };
        support.attack_blocked = true;
        const auto spent = run();
        expect(spent.surge_admitted, "two-role control missing");
        support.attack_blocked = false;
        expect(attack_range_allows(board, f.defs, 3, 3, 17), "support cannot fire in place");
        const auto before = f.g;
        const auto live = run();
        expect(live.surge_admitted, "optional role suppressed legal entry");
        const auto& plan = live.candidates.at(live.ordinary_shortlist_count);
        expect(plan.feasible && plan.surge && plan.surge->reserve == f.intent.reserve &&
               plan.surge->vanguard == f.intent.vanguard, "required roles changed");
        const bool mobile = behavior == 0 && march > 0;
        expect(plan.surge->prep == (mobile ? f.intent.prep : 0) &&
               plan.directives.front().assigned_reserves.size() == (mobile ? 3U : 2U),
               "wrong preparation binding");
        expect(live.ordinary_shortlist_count == spent.ordinary_shortlist_count &&
               live.nodes_evaluated <= cfg.max_node_budget && f.g == before, "search changed input or limits");
        if (mobile) continue;
        auto stale = plan;
        stale.surge->prep = f.intent.prep;
        stale.directives.front().assigned_reserves.push_back(f.intent.prep);
        const auto external = evaluate_theater_joint_candidates(board,f.defs,f.g.battle,0,{stale},1,cfg);
        expect(!external.surge_admitted && !external.chosen() &&
               external.candidates.at(0).infeasibility_reason ==
                   (march ? "stationary_garrison_off_tile_reserve" : "reserve_cannot_execute_directive"),
               "external invalid role was silently rewritten or allowed");
    }
}
void no_shortlist_displacement() {
    Fixture f;
    // Cap max_candidates to the exact ordinary shortlist size (1 here, and also verify with 2) so any pre-shortlist
    // insertion would displace an ordinary candidate.
    for (int max_cands : {1, 2, 8}) {
        JointSearchConfig cfg{};
        cfg.max_candidates = max_cands;
        cfg.max_node_budget = 96;
        auto defs_off = f.defs;
        CandidateDecision enabled(0, true);
        defs_off.ai_ablation.operator_trial = {0, 0U};
        defs_off.ai_ablation.operator_trial.override_operators = true;
        auto defs_on = f.defs;
        defs_on.ai_ablation.operator_trial = {0, 1U};

        const auto off = evaluate_theater_joint_tree(f.g.position, defs_off, f.g.battle, 0, cfg);
        const auto on = evaluate_theater_joint_tree(f.g.position, defs_on, f.g.battle, 0, cfg);
        expect(off.ordinary_shortlist_count > 0 && off.ordinary_shortlist_count == on.ordinary_shortlist_count,
               "ordinary shortlist count must be invariant under U");
        for (int i = 0; i < off.ordinary_shortlist_count; ++i) {
            expect(off.candidates[i].id == on.candidates[i].id &&
                   off.candidates[i].label == on.candidates[i].label &&
                   off.candidates[i].directives == on.candidates[i].directives &&
                   off.candidates[i].feasible == on.candidates[i].feasible &&
                   !on.candidates[i].surge.has_value(),
                   "ordinary shortlisted candidate displaced or reordered by U");
        }
        expect(on.surge_admitted && static_cast<int>(on.candidates.size()) > on.ordinary_shortlist_count &&
               on.candidates[on.ordinary_shortlist_count].surge.has_value(),
               "surge must be appended after ordinary shortlist");
        expect(off.nodes_evaluated <= cfg.max_node_budget && on.nodes_evaluated <= cfg.max_node_budget,
               "matched total node budget exceeded");
        // The canonical prefix includes the optional operation. Its width for
        // scheduler selection counts only ordinary proposals, in either order.
        const auto prefix = static_cast<std::size_t>(on.ordinary_shortlist_count) + 1;
        const auto repeat = evaluate_theater_joint_candidates(f.g.position, defs_on, f.g.battle, 0,
                                                                 on.candidates, prefix, cfg);
        expect(repeat.ordinary_shortlist_count == on.ordinary_shortlist_count &&
                   repeat.candidates == on.candidates && repeat.chosen_candidate_id == on.chosen_candidate_id &&
                   repeat.nodes_evaluated == on.nodes_evaluated,
               "external U prefix changed ordinary width or search result");
        auto roots = on.candidates;
        std::swap(roots.front(), roots[prefix - 1]);
        const auto batch = evaluate_theater_joint_batch(f.g.position, defs_on, f.g.battle, 0, false,
                                                        {{roots, prefix}, {roots, 1}}, cfg);
        expect(batch.preparations == 1 && batch.supplied.size() == 2 &&
                   batch.supplied[0].ordinary_shortlist_count == on.ordinary_shortlist_count &&
                   batch.supplied[1].ordinary_shortlist_count == 0,
               "permuted U or roots outside the canonical prefix counted as ordinary");
        if (max_cands == 8 && CandidateDecision::built) {
            // Keep the canonical prefix fixed at seven. The eighth legal
            // ordinary alternative is widened. A rejected row or a probe
            // cannot replace it when deciding if a full UCB pass fits.
            std::vector<JointCandidate> pool(8, off.candidates.front());
            for (int j = 0; j < 8; ++j) pool[j].directives.front().priority = 70 + j;
            pool.back().from_widening = true;
            auto rejected = pool;
            rejected.back().directives.front().target = f.g.position.grid.tile_count();
            auto extended = pool;
            extended.insert(extended.begin() + 7, on.candidates[prefix - 1]);
            auto narrow = rejected;
            narrow.insert(narrow.begin() + 7, on.candidates[prefix - 1]);
            const auto test = evaluate_theater_joint_batch(f.g.position, defs_on, f.g.battle, 0, false,
                {{pool, 7}, {extended, 8}, {rejected, 7}, {narrow, 8}}, cfg);
            expect(test.preparations == 1 && test.supplied.size() == 4, "expected a single prepared context");
            for (int j = 0; j < 4; ++j) {
                const auto& t = test.supplied[j];
                expect(t.ordinary_shortlist_count == 7 && t.surge_admitted == (j % 2 == 1) &&
                       t.candidates.back().feasible == (j < 2) && t.nodes_evaluated <= 96,
                       "ordinary and supplemental eligibility changed");
                expect(t.adjudication_mode.starts_with("staged_") == (j < 2),
                       "widened ordinary roots must count toward the common budget");
            }
        }
        int visits_off = 0, visits_on = 0;
        for (const auto& c : off.candidates) visits_off += c.root_visits;
        for (const auto& c : on.candidates) visits_on += c.root_visits;
        expect(visits_on == on.determinizations_used && visits_on > 0,
               "explicit root_visits must reconcile with ISMCTS determinizations");
        if (off.candidates.size() > 1) {
            expect(visits_off == off.determinizations_used, "U-off root_visits reconciliation");
        }
    }
}
void min_root_visits_matched_budget() {
    Fixture f;
    JointSearchConfig cfg{};
    cfg.max_candidates = 8;
    cfg.max_node_budget = 96;

    for (unsigned mask : {0U, 1U}) {
        auto defs = f.defs;
        defs.ai_ablation.operator_trial = {0, mask, false, false, true};
        const auto tr = evaluate_theater_joint_tree(f.g.position, defs, f.g.battle, 0, cfg);
        expect(tr.nodes_evaluated <= cfg.max_node_budget, "min_root_visits exceeded total budget");
        const int canon_end = tr.ordinary_shortlist_count + (tr.surge_admitted ? 1 : 0);
        int sum_visits = 0;
        for (int i = 0; i < static_cast<int>(tr.candidates.size()); ++i) {
            const auto& c = tr.candidates[i];
            sum_visits += c.root_visits;
            if (i < canon_end && c.feasible && tr.candidates.size() > 1) {
                expect(c.root_visits >= 1, "canonical candidate starved under min_root_visits");
            }
        }
        if (tr.candidates.size() > 1) {
            expect(sum_visits == tr.determinizations_used, "root_visits sum mismatch under min_root_visits");
        }
    }

    // Also verify tight-budget multi-candidate coverage (budget=32) never exceeds budget and covers canonical roots.
    JointSearchConfig tight{};
    tight.max_candidates = 8;
    tight.max_node_budget = 32;
    auto defs_on = f.defs;
    defs_on.ai_ablation.operator_trial = {0, 1U, false, false, true};
    const auto tr_tight = evaluate_theater_joint_tree(f.g.position, defs_on, f.g.battle, 0, tight);
    expect(tr_tight.nodes_evaluated <= tight.max_node_budget, "tight budget exceeded");
    expect(tr_tight.surge_admitted && tr_tight.candidates[tr_tight.ordinary_shortlist_count].root_visits >= 1,
           "tight budget starved surge candidate");
}
void bound_cluster_order() {
    // Same actors, same order and visibility. A commitment must not reshuffle
    // actors already selected by normal coupling, even if its seed can enter.
    for (int movement : {2, 4}) {
        Fixture f;
        f.bind();
        auto& g = f.g;
        g.position.tiles[15].unit->movement = movement;
        const auto& order = g.position.countries.at(0).front;
        const auto belief = build_theater_belief_state(g.position, f.defs, g.battle, 0, f.vis);
        const auto initial = g;
        auto run = [&](unsigned mask, OepClusterDiagnostics& diagnostics) {
            f.defs.ai_ablation.operator_trial = {0, mask};
            return plan_oep_tactical_action(g.position, f.defs, g.battle, 0, g.bounds, {16, {AiCategory::attack}},
                                            &order, f.vis, &belief, &diagnostics);
        };
        OepClusterDiagnostics ordinary, enabled;
        const auto base = run(2U, ordinary);
        const auto active = run(3U, enabled);
        expect(g == initial && ordinary.ran_oep && enabled.ran_oep && ordinary.cluster_friendly_count == 3 &&
               enabled.cluster_friendly_count == 3 && ordinary.seed_hash == enabled.seed_hash,
               "binding reshuffled the same local actors or changed authoritative state");
        if (movement == 2) {
            expect(!enabled.surge_seeds && ordinary == enabled && base == active,
                   "unreachable reserve changed ordinary search");
        } else {
            expect(enabled.surge_seeds == 1, "preserving ordinary order suppressed an available seed");
        }
    }
}

void bound_cluster_links() {
    Fixture f;
    f.bind();
    auto& b = f.g.position;
    b.grid = {7, 7, false};
    b.tiles.resize(49);
    b.geographic_sectors.resize(49, 0);
    f.g.bounds = {0, 0, 7, 7};
    // Tile 42 is coupled only through the routine roles. Tile 9 competes
    // for the last slot when the cluster is capped at the triad size.
    b.tiles[42] = b.tiles[15];
    b.tiles[42].unit->identity = allocate_unit_identity(b);
    b.countries.at(0).territory_order.push_back(42);
    b.tiles[9].unit = b.tiles[16].unit;
    b.tiles[9].unit->identity = allocate_unit_identity(b);
    f.vis = compute_theater_visibility(b, f.defs, 0);
    const auto& order = b.countries.at(0).front;
    const auto belief = build_theater_belief_state(b, f.defs, f.g.battle, 0, f.vis);
    const auto scan = scan_board_tactically(b, f.defs, 0, f.g.bounds, f.vis, &belief);
    auto tiers = classify_unit_tiers_with_scan(b, f.defs, 0, f.g.bounds, &order, f.vis, scan);
    for (auto& unit : tiers) {
        unit.tier = (unit.tile == 15 || unit.tile == 16) ? UnitAbstractionTier::routine : UnitAbstractionTier::active;
    }
    auto cluster = [&](unsigned mask, int capacity) {
        f.defs.ai_ablation.operator_trial = {0, mask};
        OepClusterConfig config;
        config.max_cluster_units = capacity;
        ClusterContext ctx;
        expect(build_cluster_context(b, f.defs, 0, f.g.bounds, &order, f.vis, scan, tiers, 3, false, config, ctx),
               "missing cluster around prep");
        const auto first = ctx.friendly_world_tiles.begin();
        std::vector<int> tiles(first, first + ctx.initial_state.friendly_count);
        expect(!tiles.empty() && tiles.front() == 3, "lost cluster anchor");
        std::sort(tiles.begin(), tiles.end());
        return tiles;
    };
    expect(cluster(2U, 8) == std::vector<int>{3, 9}, "distant peer already linked");
    expect(cluster(3U, 3) == std::vector<int>{3, 15, 16}, "full cluster lost a bound role");
    expect(cluster(3U, 8) == std::vector<int>{3, 9, 15, 16, 42}, "lost peer linked through a bound role");
}

void failed_seed_preserves_portfolio() {
    // Three higher-priority shots crowd out the preparatory strike at 17.
    // Vary physical reach and ordinary slot pressure independently.
    for (bool crowded : {false, true}) for (int movement : {2, 4}) {
        Fixture f;
        f.bind();
        auto& b = f.g.position;
        b.tiles[15].unit->movement = movement;
        for (int t : {1, 5, 8, 11, 18}) {
            if (!crowded && t > 8) continue;
            auto& cell = b.tiles[t];
            expect(!cell.active && b.grid.distance(3, t) == 2, "unexpected shot geometry");
            cell.active = true;
            cell.terrain_id = 0;
            cell.movement_cost = 2;
            cell.country = 1;
            cell.unit = b.tiles[17].unit;
            cell.unit->identity = allocate_unit_identity(b);
            cell.unit->strength = 1;
            cell.unit->objective = 1;
            b.countries.at(1).territory_order.push_back(t);
        }
        f.vis = compute_theater_visibility(b, f.defs, 0);
        auto belief = build_theater_belief_state(b, f.defs, f.g.battle, 0, f.vis);
        auto ctx = cluster(f, belief, false);
        const auto proof = can_complete_second_echelon_entry(ForecastEntry{f.view(), 9}, f.intent, 17);
        expect(static_cast<bool>(proof) == (movement == 4), "physical opening control");
        const auto count = ctx.action_counts;
        const auto& order = b.countries.at(0).front;
        const auto p = std::ranges::find(ctx.friendly_world_tiles, 3) - ctx.friendly_world_tiles.begin();
        expect(p < ctx.initial_state.friendly_count, "missing preparatory role");
        const auto& actions = ctx.actions[p];
        const auto targets_city = [&](const OepAction& a) {
            return a.kind == OepActionKind::attack_only && a.target_idx == ctx.tile_map.find(17);
        };
        expect(!std::ranges::any_of(actions, targets_city) && (count[p] == kMaxUnitActions) == crowded &&
               std::ranges::none_of(actions, &OepAction::is_filler), "test needs pruned attack and meaningful actions");
        prepare_surge_seed(ctx, b, f.defs, 1, &order, f.vis, {});
        if (movement == 2 || crowded) {
            expect(ctx.surge.entry_action < 0 && ctx.action_counts == count &&
                   !std::ranges::any_of(actions, targets_city), "failed entry changed the ordinary attack list");
        } else {
            expect(ctx.surge.entry_action > 0 && ctx.surge.prep == p && ctx.surge.prep_action > 0 &&
                   targets_city(actions[ctx.surge.prep_action]), "valid entry lost its preparatory strike");
        }
    }
}

void protected_slot_is_not_spare() {
    Fixture f(true, false);
    f.bind();
    auto& b = f.g.position;
    b.tiles[14] = b.tiles[17];
    b.tiles[14].unit.reset();
    b.countries.at(1).territory_order.push_back(14);
    f.vis = compute_theater_visibility(b, f.defs, 0);
    auto belief = build_theater_belief_state(b, f.defs, f.g.battle, 0, f.vis);
    auto ctx = cluster(f, belief, false);
    const auto e = std::ranges::find(ctx.friendly_world_tiles, 15) - ctx.friendly_world_tiles.begin();
    const auto v = std::ranges::find(ctx.friendly_world_tiles, 16) - ctx.friendly_world_tiles.begin();
    expect(e < ctx.initial_state.friendly_count && v < ctx.initial_state.friendly_count, "missing bound actors");
    const auto city = ctx.tile_map.find(14);
    auto& actions = ctx.actions[e];
    const auto direct = std::ranges::find_if(actions, [&](const OepAction& a) {
        return a.kind == OepActionKind::move_only && a.landing_idx == city && a.is_objective_capture &&
               !a.requires_vacant_landing;
    });
    expect(city >= 0 && direct != actions.end(), "missing independent direct capture");
    actions[1] = *direct;
    ctx.action_counts[e] = 2;
    ctx.friendly_tiers[e] = UnitAbstractionTier::active;
    // Keep the stationary strike but not a separate move-and-attack option.
    // A valid opening now needs an additional cavalry follow-up.
    auto& cavalry = ctx.actions[v];
    const auto shot = std::ranges::find_if(cavalry, [&](const OepAction& a) {
        return a.kind == OepActionKind::attack_only && a.target_idx == ctx.tile_map.find(17);
    });
    expect(shot != cavalry.end(), "missing cavalry strike");
    cavalry[1] = *shot;
    ctx.action_counts[v] = 2;
    ctx.friendly_tiers[v] = UnitAbstractionTier::active;
    ctx.blitz_counts[v] = 1;
    OepClusterConfig cfg{};
    cfg.max_active_actions = 2;
    const auto count = ctx.action_counts;
    prepare_surge_seed(ctx, b, f.defs, 1, &b.countries.at(0).front, f.vis, cfg);
    expect(ctx.surge.entry_action < 0 && ctx.action_counts == count && ctx.blitz_counts[v] == 1 &&
           actions[1].landing_idx == city && !actions[1].surge_entry, "only direct capture displaced by U");
    // The relief pass can tag a formerly expendable filler. Its slot is now in use.
    actions[1].landing_idx = ctx.tile_map.find(9);
    actions[1].is_objective_capture = false;
    actions[1].is_filler = true;
    actions[1].is_city_relief = true;
    prepare_surge_seed(ctx, b, f.defs, 1, &b.countries.at(0).front, f.vis, cfg);
    expect(ctx.surge.entry_action < 0 && ctx.blitz_counts[v] == 1 && actions[1].is_city_relief,
           "relief tag lost or cavalry table edited before admission");
    actions[1].is_city_relief = false;
    prepare_surge_seed(ctx, b, f.defs, 1, &b.countries.at(0).front, f.vis, cfg);
    expect(ctx.surge.entry_action == 1 && actions[1].surge_entry && ctx.blitz_counts[v] == 2 &&
           ctx.surge.blitz == 1 && ctx.action_counts[e] == 2, "unassigned filler failed to admit cavalry entry");
}

void oep_slot_protection_and_parity() {
    struct EventCapture final : DecisionObserver {
        std::map<std::string, int> counts;
        void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                             std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
        void national_review(const JointDecisionTrace&, const CombatSnapshot&) override {}
        void relief_moves(std::span<const int>) override {}
        void routine_bypass() override {}
        void oep_candidate(int, int, bool, bool) override {}
        void opportunity(const CombatSnapshot&, const CombatDefinitions&, int,
                         const PlanObservation&, const std::optional<AiPlan>&) override {}
        void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
        void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
        void operator_event(int, std::string_view event, std::int64_t value) override {
            counts[std::string(event)] += static_cast<int>(value);
        }
    };

    // 1. Reserve portfolio padded to cap=12 by filler vacant moves MUST NOT block prepare_surge_seed.
    {
        Fixture f(false, false);
        f.bind();
        auto belief = build_theater_belief_state(f.g.position, f.defs, f.g.battle, 0, f.vis);
        auto ctx = cluster(f, belief);
        int e_slot = -1, v_slot = -1;
        for (int u = 0; u < ctx.initial_state.friendly_count; ++u) {
            const auto id = f.g.position.tiles[ctx.friendly_world_tiles[u]].unit->identity;
            if (id == f.intent.reserve) e_slot = u;
            if (id == f.intent.vanguard) v_slot = u;
        }
        expect(e_slot >= 0 && v_slot >= 0, "surge roles present in cluster");
        // Artificially pad e_slot to full pivotal cap (12) with filler moves (exact failure mode seen on 80% of 1805 states).
        OepClusterConfig cfg{};
        const int e_cap = cfg.max_pivotal_actions;
        ctx.friendly_tiers[e_slot] = UnitAbstractionTier::pivotal;
        while (ctx.action_counts[e_slot] < e_cap) {
            OepAction filler{};
            filler.kind = OepActionKind::move_only;
            filler.landing_idx = ctx.initial_state.friendlies[e_slot].tile_idx;
            filler.is_filler = true;
            ctx.actions[e_slot][ctx.action_counts[e_slot]++] = filler;
        }
        expect(ctx.action_counts[e_slot] == e_cap, "reserve padded to full cap");
        // Also prune vanguard to Active cap=4 with ONLY stationary attack_only + filler (dropping move_attack).
        ctx.friendly_tiers[v_slot] = UnitAbstractionTier::active;
        ctx.action_counts[v_slot] = 1; // action[0] = wait
        OepAction stat_atk{};
        stat_atk.kind = OepActionKind::attack_only;
        stat_atk.landing_idx = ctx.initial_state.friendlies[v_slot].tile_idx;
        stat_atk.target_idx = ctx.tile_map.find(f.intent.target);
        stat_atk.target_enemy_slot = ctx.initial_state.tiles[stat_atk.target_idx].occupant_slot;
        stat_atk.prior_score = 100;
        ctx.actions[v_slot][ctx.action_counts[v_slot]++] = stat_atk;
        while (ctx.action_counts[v_slot] < cfg.max_active_actions) {
            OepAction filler{};
            filler.kind = OepActionKind::move_only;
            filler.landing_idx = ctx.initial_state.friendlies[v_slot].tile_idx;
            filler.is_filler = true;
            ctx.actions[v_slot][ctx.action_counts[v_slot]++] = filler;
        }
        ctx.surge = {};
        oep_detail::prepare_surge_seed(ctx, f.g.position, f.defs, f.g.battle.round,
                                       &f.g.position.countries.at(0).front, f.vis, cfg);
        expect(ctx.surge.entry_action >= 1 && ctx.surge.entry_action < e_cap && ctx.action_counts[e_slot] == e_cap,
               "protected reserve surge_entry must evict filler without exceeding cap");
        expect(ctx.surge.attack_action >= 1 && ctx.surge.attack_action < cfg.max_active_actions &&
               ctx.action_counts[v_slot] == cfg.max_active_actions &&
               ctx.actions[v_slot][ctx.surge.attack_action].kind == OepActionKind::move_attack,
               "protected active vanguard move_attack must be restored within cap");
    }

    // A move into the vacated city is conditional on the live operation.
    // Preparatory fire can clear it too soon, before the vanguard attacks.
    for (const int hp : {1, 25}) {
        Fixture prep;
        prep.g.position.tiles[17].unit->strength = hp;
        prep.bind();
        const auto belief = build_theater_belief_state(prep.g.position, prep.defs, prep.g.battle, 0, prep.vis);
        const auto ctx = cluster(prep, belief);
        OepGenome genome{};
        expect(make_surge_seed(ctx, genome) && ctx.surge.prep >= 0, "three-role rollout seed");
        const auto& s = ctx.surge;
        LocalClusterState after{};
        auto first_only = genome;
        first_only.action_idx[s.vanguard] = first_only.action_idx[s.reserve] = 0;
        (void)simulate_ply1_genome(ctx, first_only, after);
        const bool cleared = after.tiles[s.target].occupant_side == 0;
        expect(cleared == (hp == 1) && after.friendlies[s.prep].attack_blocked, "prep-only control");
        (void)simulate_ply1_genome(ctx, genome, after);
        if (cleared) {
            // Replay the same bound strike through command settlement, without
            // requiring the search to choose this seed in an ordinary game.
            prep.defs.ai_ablation.operator_trial.select_admitted_seed = true;
            const auto first = tick(prep.g, prep.defs, true);
            expect(first.plan && first.plan->source == 3 && first.plan->intermediate == 17 &&
                       !prep.g.position.tiles[17].unit && !selected_surge(prep.view()) &&
                       prep.g.position.tiles[15].unit->identity == prep.intent.reserve,
                   "live clearing shot retires the entry and leaves reserve available");
            expect(after.friendlies[s.reserve].tile_idx == s.path[0] &&
                       after.tiles[s.target].owner_side == 2 && after.friendlies[s.prep].attack_blocked,
                   "rollout credited a cancelled entry after prep cleared the target");
        } else {
            expect(after.friendlies[s.reserve].tile_idx == s.target && after.tiles[s.target].owner_side == 1,
                   "vanguard clear after non-lethal prep still opens entry");
            auto before_entry = genome;
            before_entry.action_idx[s.reserve] = 0;
            LocalClusterState stopped{};
            (void)simulate_ply1_genome(ctx, before_entry, stopped);
            expect(surge_path_open(ctx, stopped), "open entry before reserve moves");
            stopped.friendlies[s.reserve].morale = -3;
            expect(!surge_path_open(ctx, stopped), "routed reserve cannot enter");
        }
    }

    // 2. Preparatory artillery shot leaving defender alive MUST keep surge active until vanguard acts,
    //    and state invalidation after prep MUST explicitly cancel with u_cancel_prep_invalidated.
    {
        Fixture prep;
        prep.g.position.tiles[17].unit->strength = 100;
        prep.defs.ai_ablation.operator_trial.select_admitted_seed = true;
        auto trace = evaluate_theater_joint_tree(prep.g.position, prep.defs, prep.g.battle, 0);
        auto selected = std::ranges::find_if(trace.candidates, [&](const auto& c) {
            return c.feasible && c.surge && *c.surge == prep.intent;
        });
        expect(selected != trace.candidates.end(), "three-role joint candidate for prep revalidation");
        commit_theater_joint_candidate(prep.g.position, prep.defs, prep.g.battle, 0, trace, &*selected);

        EventCapture cap;
        decision_observer = &cap;
        auto first = tick(prep.g, prep.defs, true);
        expect(first.plan && first.plan->source == 3 && first.plan->intermediate == 17, "prep shot fired first");
        expect(prep.g.position.tiles[17].unit && selected_surge(prep.view()).has_value(),
               "non-lethal prep shot must keep surge active for vanguard");
        expect(cap.counts["u_prep_kept"] == 1, "explicit u_prep_kept trace event");

        // Branch A: vanguard continues next (16 -> 9 attacking 17); surviving defender then retires cleanly.
        auto cont = prep.g;
        auto second = tick(cont, prep.defs, true);
        expect(second.plan && second.plan->kind == AiPlanKind::move_attack && second.plan->source == 16 &&
               second.plan->intermediate == 9 && second.plan->destination == 17,
               "vanguard must follow up immediately after surviving prep shot");
        auto third = tick(cont, prep.defs, true);
        expect(third.action && std::get<AttackResult>(third.action->action).status == AttackStatus::applied,
               "vanguard attack settled");
        if (cont.position.tiles[17].unit) {
            expect(!selected_surge({cont.position, prep.defs, 0, cont.battle.round, prep.vis}).has_value() &&
                   cap.counts["u_cancel_defender_survived"] >= 1,
                   "surviving defender after vanguard attack retires with explicit cancellation");
        }

        // Branch B: if state changes so vanguard is immobilized before prep finishes, prep explicitly cancels!
        Fixture inv;
        inv.g.position.tiles[17].unit->strength = 100;
        inv.bind();
        inv.g.position.tiles[16].unit->movement = 0; // State invalidated vanguard's march!
        cap.counts.clear();
        finish_surge_attack(inv.g.position, inv.defs, inv.g.battle.round, 0, inv.intent.prep, 17);
        expect(!selected_surge(inv.view()).has_value() && cap.counts["u_cancel_prep_invalidated"] == 1,
               "invalidated state after prep must emit u_cancel_prep_invalidated");
        decision_observer = nullptr;
    }
}
void surge_expand_toggle_and_purity() {
    Fixture f;
    auto& board = f.g.position;
    // Place the existing surge setup {3,9,15,16,17} in Sector 2 (a tertiary AI sector not chosen as lead in COA 0..7).
    for (int t : {3, 9, 15, 16, 17}) {
        board.geographic_sectors[static_cast<std::size_t>(t)] = 2;
        if (board.tiles[static_cast<std::size_t>(t)].unit && board.tiles[static_cast<std::size_t>(t)].force_country() == 0) {
            board.tiles[static_cast<std::size_t>(t)].unit->command_sector = 2;
        }
    }
    auto activate = [&](int t, int owner, int sec) {
        auto& cell = board.tiles[static_cast<std::size_t>(t)];
        cell.active = true;
        cell.terrain_id = 0;
        cell.movement_cost = 2;
        cell.country = owner;
        board.geographic_sectors[static_cast<std::size_t>(t)] = static_cast<std::uint8_t>(sec);
        board.countries[owner].territory_order.push_back(t);
    };
    auto place_u = [&](int t, std::size_t def_idx, int hp, int sec) {
        CombatUnitSnapshot u{};
        u.identity = allocate_unit_identity(board);
        u.definition_index = def_idx;
        u.strength = u.maximum_strength = hp;
        u.movement = 4;
        u.command_sector = sec;
        board.tiles[static_cast<std::size_t>(t)].unit = u;
    };
    // Sector 0 (primary): heavily threatened own capital at 28 + enemy force at 29, 30.
    activate(28, 0, 0);
    activate(29, 1, 0);
    activate(30, 1, 0);
    board.tiles[28].construction = ConstructionSnapshot{0, 2, 0, false, 0, 0, 100, 100};
    board.tiles[28].objective = 1;
    f.g.battle.command_centers.push_back(28);
    place_u(28, 0, 40, 0);
    place_u(29, 0, 100, 0);
    place_u(30, 0, 100, 0);
    // Sector 1 (secondary): threatened own city at 7 + enemy at 0 (clear of 15/16 ZOC and keeps 34 dark).
    activate(7, 0, 1);
    activate(0, 1, 1);
    board.tiles[7].construction = ConstructionSnapshot{0, 2, -1, false, 0, 0, 100, 100};
    board.tiles[7].objective = 1;
    f.g.battle.command_centers = {28, 7, 17};
    place_u(7, 0, 50, 1);
    place_u(0, 0, 90, 1);
    // Keep tile 34 strictly unobserved (dark) in Sector 0 for fog-purity verification.
    board.geographic_sectors[34] = 0;
    const auto vis = compute_theater_visibility(board, f.defs, 0);
    expect(vis[17] != 0 && vis[34] == 0, "test fixture requires visible target 17 and dark tile 34");

    JointSearchConfig cfg{};
    cfg.max_candidates = 8;
    cfg.max_node_budget = 96;

    auto defs_off = f.defs;
    defs_off.ai_ablation.operator_trial = {0, 0U, false, false, true, false};
    auto defs_u_only = f.defs;
    defs_u_only.ai_ablation.operator_trial = {0, 1U, false, false, true, false};
    auto defs_expand = f.defs;
    defs_expand.ai_ablation.operator_trial = {0, 1U, false, false, true, true};

    const auto tr_off = evaluate_theater_joint_tree(board, defs_off, f.g.battle, 0, cfg);
    const auto tr_u = evaluate_theater_joint_tree(board, defs_u_only, f.g.battle, 0, cfg);
    const auto tr_exp = evaluate_theater_joint_tree(board, defs_expand, f.g.battle, 0, cfg);

    expect(!tr_u.surge_admitted, "without surge_expand, tertiary sector 2 target must stay gated");
    expect(tr_exp.surge_admitted, "surge_expand toggle must uncover natural non-lead AI-sector city 17");
    {
        auto pinned = board;
        pinned.tiles[3].unit->behavior = 3;
        auto strict = defs_expand;
        strict.ai_ablation.operator_trial.coord_handoff_stationary_reserve_guard = true;
        const auto result = evaluate_theater_joint_tree(pinned, strict, f.g.battle, 0, cfg);
        expect(result.surge_admitted &&
               !result.candidates.at(result.ordinary_shortlist_count).surge.value().prep,
               "optional stationary role blocked expanded proposal");
    }
    expect(tr_exp.nodes_evaluated <= cfg.max_node_budget, "surge_expand exceeded matched node budget");
    expect(tr_off.ordinary_shortlist_count == tr_exp.ordinary_shortlist_count,
           "surge_expand must not change ordinary shortlist count");
    for (int i = 0; i < tr_off.ordinary_shortlist_count; ++i) {
        expect(tr_off.candidates[static_cast<std::size_t>(i)].label ==
                   tr_exp.candidates[static_cast<std::size_t>(i)].label &&
               tr_off.candidates[static_cast<std::size_t>(i)].directives ==
                   tr_exp.candidates[static_cast<std::size_t>(i)].directives &&
               !tr_exp.candidates[static_cast<std::size_t>(i)].surge.has_value(),
               "surge_expand displaced or altered an ordinary shortlisted candidate");
    }
    const auto& sc = tr_exp.candidates[static_cast<std::size_t>(tr_exp.ordinary_shortlist_count)];
    expect(sc.surge.has_value() && sc.surge->target == 17 && sc.surge->sector == 2 &&
               sc.label == "second_echelon_surge_exp" && sc.root_visits >= 1,
           "expanded surge candidate must target sector 2 tile 17 and receive >= 1 root visit");

    // Fog-of-war purity: mutating dark tile 34 must produce an identical trace.
    auto dark_mut = board;
    dark_mut.tiles[34].unit.reset();
    dark_mut.next_unit_identity += 999;
    const auto tr_exp_mut = evaluate_theater_joint_tree(dark_mut, defs_expand, f.g.battle, 0, cfg);
    expect(tr_exp_mut.chosen_candidate_id == tr_exp.chosen_candidate_id &&
               tr_exp_mut.candidates == tr_exp.candidates,
           "dark tile mutation affected surge_expand evaluation");

    // Human-sector sovereignty: protecting Sector 2 as player_sector must forbid expanded surge on Sector 2.
    auto sov = board;
    sov.countries[0].ai_controlled = false;
    sov.delegated_turn = true;
    sov.player_sector = 2;
    const auto tr_sov = evaluate_theater_joint_tree(sov, defs_expand, f.g.battle, 0, cfg);
    expect(!tr_sov.surge_admitted, "surge_expand must respect player_sector sovereignty");

    // Staged budget allocator fog-of-war purity & zero-U-privilege verification on the same fixture.
    for (unsigned mask : {0U, 1U}) {
        auto d_stg = f.defs;
        d_stg.ai_ablation.operator_trial = {0, mask, false, false, false, mask != 0U, true};
        const auto tr_s = evaluate_theater_joint_tree(board, d_stg, f.g.battle, 0, cfg);
        expect(tr_s.chosen() != nullptr && tr_s.nodes_evaluated <= cfg.max_node_budget,
               "staged allocator exceeded budget with operator_trial toggle");
        expect(tr_s.screen_nodes_spent + tr_s.contender_nodes_spent + tr_s.final_nodes_spent == tr_s.nodes_evaluated,
               "staged allocator stage budgets did not reconcile");
        const auto tr_s_mut = evaluate_theater_joint_tree(dark_mut, d_stg, f.g.battle, 0, cfg);
        expect(tr_s_mut.chosen_candidate_id == tr_s.chosen_candidate_id &&
                   tr_s_mut.candidates == tr_s.candidates,
               "dark tile mutation affected staged budget allocator");
        // Verify candidate-order invariance even when surge candidate is present!
        auto rev = tr_s.candidates;
        std::reverse(rev.begin(), rev.end());
        const auto tr_s_rev = evaluate_theater_joint_candidates(board, d_stg, f.g.battle, 0, rev,
                                                                static_cast<std::size_t>(tr_s.ordinary_shortlist_count), cfg);
        expect(tr_s_rev.chosen() != nullptr &&
                   tr_s_rev.chosen()->directives == tr_s.chosen()->directives &&
                   tr_s_rev.chosen()->surge == tr_s.chosen()->surge &&
                   tr_s_rev.chosen()->total_score == tr_s.chosen()->total_score,
               "staged allocator was sensitive to candidate order with surge candidate");
    }
}
// Probe the whole production chain with no override, committed directive,
// fixture selection, or requested action. Keep choices free across revisions.
void free_choice() {
    if (!CandidateDecision::built) return;
    static int fields, seeds, selected, verified, arrived, queued, survived;
    operator_counter = [](int, std::string_view name, std::int64_t) {
        fields += name == "g_field";
        seeds += name == "u_seed";
        selected += name == "u_seed_selected";
        verified += name == "u_verified";
        queued += name == "u_entry_queued";
        arrived += name == "u_entry_arrived";
        survived += name == "u_cancel_defender_survived";
    };
    for (int hp : {15, 100}) {
        fields = seeds = selected = verified = arrived = queued = survived = 0;
        Fixture f(false, false);
        f.defs.ai_ablation.operator_trial = {};
        auto& b = f.g.position;
        b.tiles[17].unit->strength = hp;
        auto& extra = b.tiles.at(22);
        extra.active = true;
        extra.terrain_id = 0;
        extra.movement_cost = 2;
        extra.country = 0;
        b.countries.at(0).territory_order.push_back(22);
        extra.unit = b.tiles.at(15).unit;
        extra.unit->identity = allocate_unit_identity(b);
        auto game = cold(f.g, f.defs);
        JointDecisionTrace trace;
        int submitted = 0, applied = 0;
        std::cout << "initial defender=" << hp << " actions";
        for (int t = 0; t < 20 && game.turn.current_country == 0 && !game.battle.player_won; ++t) {
            auto r = runtime::advance_computer_play(game, f.defs, AiPolicy::enhanced, t ? nullptr : &trace);
            if (r.status == AiTickStatus::submitted && game.ai.submitted && game.ai.submitted->entry_guard)
                ++submitted;
            expect(queued == submitted, "Receipt counted a plan as an issued order");
            if (!t) {
                expect(trace.surge_considered && trace.nodes_evaluated <= 96, "normal review or budget missing");
                if (const auto* win = trace.chosen(); win && win->surge)
                    expect(trace.surge_admitted && win->feasible && win->root_visits &&
                           game.position.countries.at(0).front.reserve_unit == win->surge->reserve,
                           "unvisited or uncommitted U");
            }
            if (r.action) {
                const auto& cmd = r.action->command;
                std::cout << " " << static_cast<int>(cmd.kind) << "/" << cmd.source << "->" << cmd.target;
                if (cmd.entry_guard) {
                    expect(verified && trace.chosen() && trace.chosen()->surge, "unverified reserve command");
                    const auto& m = std::get<MovementResult>(r.action->action);
                    if (m.status == MovementStatus::applied) {
                        const auto& unit = game.position.tiles.at(cmd.target).unit;
                        expect(unit && unit->identity == cmd.entry_guard->intent.reserve, "another unit took entry");
                        ++applied;
                    }
                }
            }
            expect(arrived == applied, "Client arrival counter disagrees with the actual formation");
            if (r.status == AiTickStatus::country_advanced || r.status == AiTickStatus::inactive ||
                r.status == AiTickStatus::awaiting_prompt) break;
        }
        std::cout << " nodes=" << trace.nodes_evaluated << " chosen="
                  << (trace.chosen() ? trace.chosen()->label : "fallback") << " fields=" << fields
                  << " seeds=" << seeds << " selected=" << selected << " verified=" << verified
                  << " queued=" << queued << " applied=" << applied << " survived=" << survived << '\n';
    }
    operator_counter = nullptr;
}

void pending_move_resume() {
    // Same mover and destination as a guarded entry. With a friendly formation
    // back on the approach, only an ordinary march can cross it.
    for (auto policy : {AiPolicy::enhanced, AiPolicy::classic}) {
        for (bool occupied : {false, true}) {
            Fixture f(false, false);
            f.defs.ai_ablation.operator_trial = {};
            f.cleared();
            auto& g = f.g;
            auto& board = g.position;
            auto& v = *board.tiles[9].unit;
            v.movement = 0;
            v.attack_blocked = true;
            if (occupied) {
                board.tiles[16].unit = v;
                board.tiles[16].unit->identity = allocate_unit_identity(board);
            }
            const auto initial = g;
            const bool guarded = CandidateDecision::built && policy == AiPolicy::enhanced && !occupied;
            const auto queued = runtime::advance_computer_play(g, f.defs, policy);
            std::ostringstream receipts;
            tools::write_guarded_entry(receipts, 1, queued, g.ai, board);
            expect(guarded ? receipts.str().find("\tsubmitted\t") != std::string::npos : receipts.str().empty(),
                   "only a submitted guarded order should be recorded");
            expect(queued.plan && g.ai.submitted && g.ai.submitted->kind == AiCommandKind::move &&
                       g.ai.submitted->source == 15 && g.ai.submitted->target == 17 &&
                       g.ai.submitted->entry_guard.has_value() == guarded, "expected ordinary or guarded march");
            expect(board.tiles == initial.position.tiles &&
                       board.countries.at(0).theater_directives == initial.position.countries.at(0).theater_directives,
                   "submission consumed the mover or erased the directive");
            auto resumed = cold(g, f.defs);
            runtime::CareerState career{};
            career.content_id = g.content_id;
            career.profile_content_id = "pending-move";
            career.battle_slot = "world1805-theater.btl";
            career.battle = g;
            const auto bytes = persistence::encode_career_save(career, 1, f.defs);
            auto restored = persistence::decode_career_save(bytes, career.content_id, career.profile_content_id, f.defs);
            expect(restored.state == career, "career restored a different move");
            if (!guarded) {
                // Recreate the pre-fix, non-roundtrippable queue by hand. Both writers
                // must reject it. Neither may repair the caller's live board.
                auto ambiguous = career;
                ambiguous.battle->position.countries.at(0).front = initial.position.countries.at(0).front;
                const auto before = ambiguous;
                for (bool embedded : {false, true}) {
                    bool refused = false;
                    try {
                        if (embedded) (void)persistence::encode_career_save(ambiguous, 1, f.defs);
                        else (void)persistence::encode_game_save(*ambiguous.battle, 1, f.defs);
                    } catch (const persistence::SaveError& error) {
                        refused = error.kind == persistence::SaveErrorKind::invalid_state;
                    }
                    expect(refused && before == ambiguous, "ambiguous movement written or mutated");
                }
            } else {
                // The same obstruction appearing *after* guarded submission must
                // still invalidate the entry, even across a save at this point.
                auto stale = g;
                stale.position.tiles[16].unit = initial.position.tiles[9].unit;
                stale.position.tiles[16].unit->identity = allocate_unit_identity(stale.position);
                auto loaded = cold(stale, f.defs);
                const auto result = runtime::advance_computer_play(loaded, f.defs, policy);
                std::ostringstream rejection;
                tools::write_guarded_entry(rejection, 2, result, loaded.ai, loaded.position);
                expect(rejection.str().find("\trejected\t") != std::string::npos &&
                       rejection.str().ends_with("\t0\n"), "blocked march recorded as an arrival");
                expect(result.action && result.action->command.entry_guard &&
                           std::get<MovementResult>(result.action->action).status == MovementStatus::unreachable &&
                           loaded.position.tiles == stale.position.tiles &&
                           loaded.battle_random.state() == stale.battle_random.state() &&
                           loaded.platform_random.state() == stale.platform_random.state() &&
                           loaded.strategy_random.state() == stale.strategy_random.state(),
                       "stale guard downgraded to an independent move");
            }
            const auto action = runtime::advance_computer_play(g, f.defs, policy);
            tools::write_guarded_entry(receipts, 2, action, g.ai, board);
            if (guarded) {
                const auto id = std::to_string(f.intent.reserve);
                expect(receipts.str().find("\tapplied\t") != std::string::npos &&
                       receipts.str().ends_with("\t" + id + "\t" + id + "\n"), "missing settled reserve identity");
                std::cout << tools::guarded_entry_header << receipts.str();
            } else expect(receipts.str().empty(), "ordinary move counted as a surge");
            for (auto* state : {&resumed, &*restored.state.battle}) {
                const auto applied = runtime::advance_computer_play(*state, f.defs, policy);
                expect(applied.action && applied.action->command.entry_guard.has_value() == guarded &&
                           *state == g, "cold settlement changed the command, board or random streams");
            }
            expect(action.action && std::get<MovementResult>(action.action->action).path == std::vector<int>{15,16,17} &&
                       board.tiles[17].unit && board.tiles[17].unit->identity == f.intent.reserve,
                   "reserve failed to cross the approach");
            auto instant = initial;
            auto r = advance_ai_tick(instant.position, f.defs, instant.battle, instant.turn, instant.headquarters,
                                     instant.ai, instant.bounds, instant.battle_random, instant.platform_random,
                                     true, policy, &instant.strategy_random);
            expect(r.action && r.action->command.entry_guard.has_value() == guarded &&
                       instant.position.countries.at(0).front == board.countries.at(0).front &&
                       instant.position.tiles == board.tiles, "instant and queued marches diverged");
        }
    }
}

void independent_clear() {
    // An unseen secondary target may not disclose its occupant through the
    // country's assignment, including when that assignment will be saved.
    for (bool empty : {false, true}) {
        Fixture f;
        f.bind();
        auto& b = f.g.position;
        auto& own = b.countries.at(0);
        own.front.target = own.front.reserve_city = own.theater_directives.at(0).target = 34;
        if (empty) b.tiles[34].unit.reset();
        expect(!compute_theater_visibility(b, f.defs, 0)[34], "secondary target must be hidden");
        const auto previous = own;
        finish_surge_attack(b, f.defs, 1, 0, 0, 34);
        expect(own == previous, "unseen collateral disclosed through assignment");
    }
    {
        // Even a bound role firing elsewhere cannot earn the breach via a
        // secondary damage step on the designated target.
        Fixture f(true, true);
        auto& b = f.g.position;
        f.defs.armies[2].type = 13;
        b.tiles[5] = b.tiles[3];
        b.tiles[3].unit.reset();
        b.countries.at(0).territory_order.push_back(5);
        b.tiles[18] = b.tiles[17];
        b.tiles[18].construction.reset();
        b.tiles[18].unit->identity = allocate_unit_identity(b);
        b.countries.at(1).territory_order.push_back(18);
        b.tiles[17].unit->strength = 1;
        f.bind();
        f.g.ai.submitted = AiCommand{AiCommandKind::attack, 0, -1, 5, 18, 0, false};
        const auto command = settle(f.g, f.defs);
        const auto& action = std::get<AttackResult>(command.action);
        expect(action.status == AttackStatus::applied && action.side_tile == 17 &&
                   !b.tiles[17].unit && !selected_surge(f.view()), "secondary damage credited a breach");
    }
    {
        // Reorder an ordinary shot ahead of the two bound roles. The vanguard
        // can still move, but no longer has a target when it tries to attack.
        Fixture f(false, true);
        f.intent.prep = 0;
        f.bind();
        f.g.position.tiles[17].unit->strength = 1;
        const auto belief = build_theater_belief_state(f.g.position, f.defs, f.g.battle, 0, f.vis);
        const auto ctx = cluster(f, belief);
        const auto& s = ctx.surge;
        OepGenome genome{};
        expect(make_surge_seed(ctx, genome) && s.prep < 0 && ctx.initial_state.friendly_count == 3,
               "expected two bound roles and an independent unit");
        const int extra = genome.order[2];
        expect(ctx.friendly_world_tiles[extra] == 3, "expected independent formation at 3");
        int shot = -1;
        for (int n = 1; n < ctx.action_counts[extra]; ++n) {
            const auto& a = ctx.actions[extra][n];
            if (a.kind == OepActionKind::attack_only && a.target_idx == s.target) shot = n;
        }
        expect(shot > 0, "missing ordinary shot");
        genome.action_idx[extra] = static_cast<std::int8_t>(shot);
        std::rotate(genome.order.begin(), genome.order.begin() + 2, genome.order.begin() + 3);
        LocalClusterState after{};
        (void)simulate_ply1_genome(ctx, genome, after);
        expect(!after.tiles[s.target].occupant_side && after.friendlies[s.vanguard].tile_idx == s.vanguard_end &&
                   after.friendlies[s.reserve].tile_idx == s.path[0],
               "rollout counted an independent clear as a vanguard breach");
    }
    for (bool lethal : {false, true}) {
        Fixture f(true, true);
        f.intent.prep = 0; // The attacker belongs to neither role in this commitment.
        f.bind();
        auto& g = f.g;
        g.position.tiles[17].unit->strength = lethal ? 1 : 100;
        g.ai.submitted = AiCommand{AiCommandKind::attack, 0, -1, 3, 17, 0, false};
        const auto applied = settle(g, f.defs);
        expect(std::get<AttackResult>(applied.action).status == AttackStatus::applied &&
                   g.position.tiles[17].unit.has_value() != lethal, "independent strike control");
        expect(selected_surge(f.view()).has_value() != lethal,
               "an independent clearing shot left a false vanguard breach");
        if (lethal) {
            auto resumed = cold(g, f.defs);
            expect(!plan_surge_continuation(f.view(), g.bounds, nullptr), "unearned cavalry follow-through");
            const auto reach = query_movement(resumed.position, f.defs, 16, {0, true, -1, f.vis});
            expect(std::ranges::find(reach.destinations, 17) != reach.destinations.end(),
                   "independent capture lost after retiring the surge");
        }
    }
}

void candidate_runtime() {
    free_choice();
    {
        runtime::OperatorReceiptEvents normal, fast;
        const CandidateDecision decision(0, true);
        for (auto name : {"u_considered", "g_field", "u_forecast", "u_verified", "u_seed_selected",
                          "u_entry_without_sequence", "u_entry_rejected", "u_entry_mismatch",
                          "u_cancel_defender_survived", "u_cancel_independent_clear", "u_cancel_prep_cleared",
                          "u_cancel_prep_invalidated", "u_cancel_vanguard_lost", "u_cancel_entry_closed"}) {
            expect(!normal.first(1, name) && normal.first(0, name) == CandidateDecision::built &&
                   !normal.first(0, name) && fast.first(0, name) == CandidateDecision::built,
                   "Client receipt mixed seats, modes or repeated events");
        }
        expect(!normal.first(0, "local_plan_seed"), "Client receipt exposed detailed planning");
    }
    static std::vector<std::string_view> events;
    static runtime::OperatorReceiptEvents receipt;
    auto reset = [] { events.clear(); receipt = {}; };
    reset();
    operator_counter = [](int seat, std::string_view name, std::int64_t) {
        if (receipt.first(seat, name)) events.push_back(name);
    };
    Fixture f;
    f.cleared();
    f.defs.ai_ablation.operator_trial = {};
    auto& g = f.g;
    const auto queued = runtime::advance_computer_play(g, f.defs, AiPolicy::enhanced);
    if (!CandidateDecision::built) {
        operator_counter = nullptr;
        expect(events.empty() && (!queued.plan || !queued.plan->entry_guard), "control build enabled U");
        return;
    }
    expect(queued.plan && queued.plan->entry_guard && g.ai.submitted && g.ai.submitted->entry_guard,
           "enhanced play missed a verified entry without trial flags");
    auto resume = cold(g, f.defs);
    auto batch = resume;
    auto blocked = resume;
    expect(events == std::vector<std::string_view>{"u_verified", "u_entry_queued"},
           "A verified plan needs a distinct command, without an arrival yet");
    reset();
    const auto action = runtime::advance_computer_play(g, f.defs, AiPolicy::enhanced);
    expect(events == std::vector<std::string_view>{"u_entry_arrived"}, "Missing live arrival");
    reset();
    const auto restored = runtime::advance_computer_play(resume, f.defs, AiPolicy::enhanced);
    expect(events == std::vector<std::string_view>{"u_entry_arrived"}, "Restored order counted as new");
    reset();
    expect(runtime::advance_computer_batch(batch, f.defs, AiPolicy::enhanced, 1) == 1, "batch did not settle");
    expect(events == std::vector<std::string_view>{"u_entry_arrived"}, "Missing batch arrival");
    reset();
    blocked.position.tiles[16].unit = *blocked.position.tiles[34].unit;
    blocked.position.tiles[16].unit->identity = allocate_unit_identity(blocked.position);
    runtime::advance_computer_play(blocked, f.defs, AiPolicy::enhanced);
    operator_counter = nullptr;
    expect(events == std::vector<std::string_view>{"u_entry_rejected"}, "Rejected entry reported as arrival");
    expect(action.action && restored.action && g == resume && g == batch && g.position.tiles[17].unit &&
               g.position.tiles[17].unit->identity == f.intent.reserve &&
               std::get<MovementResult>(action.action->action).status == MovementStatus::applied &&
               !f.defs.ai_ablation.operator_trial.effective(0),
           "queued or restored U lost effective policy or leaked its scope");
}
void matched();
void resume_branch(const std::filesystem::path& dir, std::string_view label) {
    auto defs=definitions();
    defs.ai_ablation.operator_trial.select_admitted_seed=true;
    auto read=[&](std::string_view suffix) {
        std::ifstream stream(dir/(std::string(label)+std::string(suffix)),std::ios::binary|std::ios::ate);
        stream.exceptions(std::ios::failbit|std::ios::badbit);
        const auto n=stream.tellg();
        stream.seekg(0);
        std::vector<std::byte> bytes(static_cast<std::size_t>(n));
        stream.read(reinterpret_cast<char*>(bytes.data()),n);
        return bytes;
    };
    const bool survived=label.ends_with("survived");
    const bool cavalry=label.starts_with("cavalry");
    const bool instant=label.find("instant")!=std::string_view::npos;
    auto root=persistence::decode_game_save(read("-attack.ew4save"),"v35-tier1-7x5",defs);
    expect(root.format_version==persistence::current_game_format && !root.state.ai.submitted && !root.state.ai.followup,"cold attack cutpoint");
    auto& g=root.state;
    const auto reserve=g.position.tiles.at(15).unit->identity;
    for(int i=0;i<(cavalry && !survived?2:1);++i) {
        auto r=tick(g,defs,instant);
        if(!survived) {
            const bool final=!cavalry || i==1;
            expect(r.plan && (final ? r.plan->entry_guard && r.plan->entry_guard->intent.reserve==reserve :
                                     r.plan->source==16 && r.plan->intermediate==17),"fresh process role");
            if(!instant) r.action=settle(g,defs);
            const auto& move=std::get<MovementResult>(r.action->action);
            expect(move.status==MovementStatus::applied,"fresh process movement");
            if(final) expect(move.path==(cavalry?std::vector<int>{15,16}:std::vector<int>{15,16,17}),"fresh path");
        } else expect(!r.plan || !r.plan->entry_guard,"fresh survival replan");
    }
    expect(persistence::encode_game_save(g,1,defs)==read("-terminal.ew4save"),"fresh process terminal bytes/RNG");
    std::cout<<label<<" reserve_id="<<reserve<<" v28 terminal and three RNG identical\n";
}
}
int main(int argc,char**argv) try {
    if (argc==4 && std::string_view(argv[1])=="--resume") { resume_branch(argv[2],argv[3]); return 0; }
    if (argc==3) checkpoint_dir=argv[2];
    else if (argc!=2) return 2;
    std::string_view t=argv[1];
    if(t=="candidate_operator_runtime") candidate_runtime();
    else if(t=="surge_pending_move_resume") pending_move_resume();
    else if(t=="surge_independent_clear") independent_clear();
    else if(t=="surge_transport_on_land") transport_on_land();
    else if(t=="surge_guarded_path_rechecks_all_edges") projection();
    else if(t=="u_move_budget_edges") movement();
    else if(t=="u_shot_is_not_entry") shot();
    else if(t=="u_sovereignty_and_conflicts") authority();
    else if(t=="operator_queries_are_pure" || t=="hidden_swap") purity(t=="hidden_swap");
    else if(t=="u_direct_capture_without_artillery") direct_capture();
    else if(t=="u_no_shortlist_displacement") no_shortlist_displacement();
    else if(t=="u_optional_preparation") optional_preparation();
    else if(t=="u_selection_receipt") surge_selection_receipt();
    else if(t=="u_min_root_visits_matched_budget") min_root_visits_matched_budget();
    else if(t=="u_bound_cluster_order") bound_cluster_order();
    else if(t=="u_bound_cluster_links") bound_cluster_links();
    else if(t=="u_failed_seed_preserves_portfolio") failed_seed_preserves_portfolio();
    else if(t=="u_protected_slot_is_not_spare") protected_slot_is_not_spare();
    else if(t=="u_oep_slot_protection_and_parity") oep_slot_protection_and_parity();
    else if(t=="u_surge_expand_toggle_and_purity") surge_expand_toggle_and_purity();
    else if(t=="surge_post_settlement_matched_pair") matched();
    else return 2;
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }

namespace {
void matched() {
    // A three-role plan submits its artillery preparation first; if the defender survives, the sequence
    // revalidates and stays active for vanguard's follow-up, retiring only if the defender survives vanguard.
    for(bool instant:{false,true}) {
        Fixture prep;
        prep.g.position.tiles[17].unit->strength=100;
        prep.defs.ai_ablation.operator_trial.select_admitted_seed=true;
        auto trace=evaluate_theater_joint_tree(prep.g.position,prep.defs,prep.g.battle,0);
        auto selected=std::ranges::find_if(trace.candidates,[&](const auto& c) {
            return c.feasible && c.surge && *c.surge==prep.intent;
        });
        expect(selected!=trace.candidates.end(),"three-role joint candidate");
        commit_theater_joint_candidate(prep.g.position,prep.defs,prep.g.battle,0,trace,&*selected);
        auto first=tick(prep.g,prep.defs,instant);
        expect(first.plan && first.plan->source==3 && first.plan->intermediate==17,"admitted three-role preparation");
        if (!instant) first.action=settle(prep.g,prep.defs);
        expect(first.action && std::get<AttackResult>(first.action->action).status==AttackStatus::applied &&
               prep.g.position.tiles[17].unit && selected_surge(prep.view()).has_value() &&
               prep.g.position.tiles[15].unit->movement==4 && !prep.g.ai.followup,"post-prep kept for vanguard");
        // Now vanguard opens 16->9 and attacks 17; surviving 100-HP defender retires the attempted entry.
        auto open=tick(prep.g,prep.defs,instant);
        expect(open.plan && open.plan->kind==AiPlanKind::move_attack && open.plan->source==16 &&
               open.plan->intermediate==9 && open.plan->destination==17,"post-prep vanguard opening 16->9");
        if (!instant) (void)settle(prep.g,prep.defs);
        auto strike=tick(prep.g,prep.defs,instant);
        if (!instant) strike.action=settle(prep.g,prep.defs);
        expect(strike.action && std::get<AttackResult>(strike.action->action).status==AttackStatus::applied &&
               prep.g.position.tiles[17].unit && !selected_surge(prep.view()) &&
               prep.g.position.tiles[15].unit->movement==4 && !prep.g.ai.followup,"post-vanguard survival retirement");
    }
    for(bool cavalry : {false,true}) {
        Fixture f(cavalry,false);
        f.defs.ai_ablation.operator_trial.select_admitted_seed=true;
        auto& b=f.g.position;
        const auto root=f.bytes();
        store_checkpoint(cavalry?"root-cavalry":"root-infantry",f.g,f.defs);
        auto trace=evaluate_theater_joint_tree(b,f.defs,f.g.battle,0);
        const auto chosen=std::ranges::find_if(trace.candidates,[&](const auto& c) {
            return c.feasible && c.surge && c.surge->reserve==f.intent.reserve && c.surge->vanguard==f.intent.vanguard;
        });
        if (chosen==trace.candidates.end()) {
            for(const auto& c:trace.candidates) {
                std::cerr<<c.label<<" feasible="<<c.feasible<<" ";
                for(const auto& d:c.directives) std::cerr<<int(d.mission)<<"@"<<d.target<<" ";
                std::cerr<<c.infeasibility_reason<<"\n";
            }
            throw std::runtime_error("No admitted matching COA");
        }
        expect(f.bytes()==root,"proposal changed root");
        commit_theater_joint_candidate(b,f.defs,f.g.battle,0,trace,&*chosen);
        auto selected=selected_surge(f.view());
        expect(selected && *selected==f.intent,"chosen binding");
        expect(can_complete_second_echelon_entry(ForecastEntry{f.view(),cavalry?17:9},*selected,cavalry?16:17).path ==
               (cavalry?std::vector<int>{15,16}:std::vector<int>{15,16,17}), "conditional binding");
        for(bool instant : {false,true}) {
            auto common=f.g;
            if (!cavalry) {
                const auto open=tick(common,f.defs,instant);
                expect(open.plan && open.plan->kind==AiPlanKind::move_attack && open.plan->source==16 &&
                       open.plan->intermediate==9 && open.plan->destination==17,"admitted opening 16->9");
                if (!instant) {
                    expect(tick(common,f.defs,false).status==AiTickStatus::awaiting_command,"duplicate movement");
                    expect(std::get<MovementResult>(settle(common,f.defs).action).status==MovementStatus::applied,"move to 9");
                }
                expect(common.position.tiles[9].unit->identity==f.intent.vanguard && common.ai.followup &&
                       common.ai.followup->expected_unit==f.intent.vanguard,"same-actor attack followup");
            }
            const int src=cavalry?16:9;
            auto queued=common;
            auto submit=tick(queued,f.defs,false);
            expect(submit.status==AiTickStatus::submitted && queued.ai.submitted && queued.ai.submitted->source==src &&
                   queued.ai.submitted->target==17,"actual submitted attack");
            queued=cold(queued,f.defs);
            const auto attack=*queued.ai.submitted;
            store_checkpoint(std::string(cavalry?"cavalry":"infantry")+(instant?"-instant":"-queued")+"-pending",queued,f.defs);
            const bool steady=attack.kind==AiCommandKind::steady_attack;
            expect(steady || attack.kind==AiCommandKind::attack,"actual attack kind");
            // First clear/survive seeds from the independent 1..4096 attack-oracle calibration.
            constexpr std::array<int,2> seeds{7,1};
            expect(queued.position.tiles[17].unit->strength==40 && attack.kind==AiCommandKind::attack,"pinned common attack");
            std::cout<<"cavalry="<<cavalry<<" instant="<<instant<<" steady="<<steady
                     <<" cleared_seed="<<seeds[0]<<" survived_seed="<<seeds[1]<<"\n";
            static_assert(seeds[0] != 0 && seeds[1] != 0, "fixture has no matched battle RNG pair");
            for(bool survived : {false,true}) {
                auto g=instant?common:queued;
                auto oracle=common;
                const auto seed=seeds[survived?1:0];
                g.battle_random.restore_state(seed); oracle.battle_random.restore_state(seed);
                auto hit=execute_attack(oracle.position,f.defs,{0,src,17,instant,steady},oracle.battle,oracle.headquarters,
                                        oracle.battle_random,oracle.platform_random);
                const auto action=instant?tick(g,f.defs,true).action.value():settle(g,f.defs);
                expect(action.command.kind==attack.kind && std::get<AttackResult>(action.action).status==hit.status &&
                       g.position.tiles==oracle.position.tiles && g.battle_random.state()==oracle.battle_random.state() &&
                       g.platform_random.state()==oracle.platform_random.state() && g.strategy_random.state()==oracle.strategy_random.state(),
                       "real attack/RNG disagrees with direct settlement");
                expect(bool(g.position.tiles[17].unit)==survived && !g.ai.followup && !g.ai.submitted,"attack cutpoint");
                auto resumed=cold(g,f.defs);
                const std::string branch=std::string(cavalry?"cavalry":"infantry")+(instant?"-instant":"-queued")+
                                         (survived?"-survived":"-cleared");
                store_checkpoint(branch+"-attack",g,f.defs);
                if (survived) {
                    expect(g.position.countries.at(0).front.reserve_unit==0 && g.position.tiles[15].unit->movement==4,
                           "surviving defender retires only attempted entry");
                    auto ordinary=g;
                    auto normal_defs=f.defs;
                    normal_defs.ai_ablation.operator_trial.mask&=~1U;
                    const auto expected=tick(ordinary,normal_defs,instant);
                    auto one=tick(g,f.defs,instant), two=tick(resumed,f.defs,instant);
                    expect(one.plan==two.plan && one.plan==expected.plan && one.status==expected.status &&
                           (!one.plan || !one.plan->entry_guard) && g==resumed && g==ordinary,
                           "survival must match independent ordinary legal replan");
                } else {
                    if (cavalry) {
                        expect(g.position.tiles[16].unit->movement>0,"blitz unavailable after kill");
                        for(auto* state : {&g,&resumed}) {
                            auto first=tick(*state,f.defs,instant);
                            expect(first.plan && first.plan->source==16 && first.plan->intermediate==17,"live blitz capture");
                            if (!instant) (void)settle(*state,f.defs);
                            expect(state->position.tiles[17].unit->identity==f.intent.vanguard,"blitz occupier");
                        }
                    }
                    if (cavalry) {
                        auto blocked=g;
                        for (int tile:blocked.position.grid.neighbors(17)) {
                            if (tile<0 || !blocked.position.tiles[tile].active || blocked.position.tiles[tile].unit) continue;
                            auto u=*blocked.position.tiles[15].unit; u.identity=allocate_unit_identity(blocked.position);
                            blocked.position.tiles[tile].unit=u;
                        }
                        auto visible=compute_theater_visibility(blocked.position,f.defs,0);
                        expect(!plan_surge_continuation({blocked.position,f.defs,0,1,visible},blocked.bounds,nullptr),"all screens blocked");
                    }
                    const int landing=cavalry?16:17;
                    auto oracle_move=g;
                    auto mv=execute_movement(oracle_move.position,f.defs,0,15,landing,oracle_move.battle,
                               oracle_move.battle_random,oracle_move.platform_random,instant,&oracle_move.headquarters);
                    expect(mv.status==MovementStatus::applied,"movement oracle");
                    for(auto* state : {&g,&resumed}) {
                        auto entry=tick(*state,f.defs,instant);
                        if (!entry.plan || !entry.plan->entry_guard) {
                            auto visible=compute_theater_visibility(state->position,f.defs,0);
                            SurgeBoard view{state->position,f.defs,0,state->battle.round,visible};
                            auto binding=selected_surge(view);
                            std::cerr<<"screen="<<cavalry<<" bound="<<bool(binding)<<" current_round="<<view.round
                                     <<" rights="<<state->position.countries.at(0).front.reserve_unit<<" status="<<int(entry.status)
                                     <<" src="<<(entry.plan?entry.plan->source:-1)<<" proof="
                                     <<int(can_complete_second_echelon_entry(SettledEntry{view}, f.intent, landing).failure)
                                     <<" prompt="<<int(state->turn.prompt)<<"\n";
                        }
                        expect(entry.plan && entry.plan->entry_guard && entry.plan->entry_guard->intent.reserve==f.intent.reserve &&
                               entry.plan->source==15 && entry.plan->intermediate==landing,"same bound entry order");
                        if (!instant) {
                            expect(tick(*state,f.defs,false).status==AiTickStatus::awaiting_command,"duplicate entry");
                            if (state==&g) {
                                auto prompted=cold(*state,f.defs);
                                prompted.turn.prompt=TurnPrompt::round_notice;
                                auto before_prompt=prompted;
                                bool waited=false;
                                try { (void)settle(prompted,f.defs); } catch(const std::invalid_argument&) { waited=true; }
                                expect(waited && before_prompt==prompted && tick(prompted,f.defs,false).status==AiTickStatus::awaiting_prompt,
                                       "prompt must suspend pending entry without consuming it");
                                for (int probe=0;probe<4;++probe) {
                                    auto stale=cold(*state,f.defs);
                                    if (probe==0) stale.position.tiles[15].unit->identity=allocate_unit_identity(stale.position);
                                    if (probe==1) stale.position.tiles[landing].unit=stale.position.tiles[34].unit;
                                    if (probe==2) stale.position.tiles[15].unit->movement=0;
                                    if (probe==3) stale.position.countries.at(0).theater_directives.at(0).target=34;
                                    auto expected=stale;
                                    expected.ai.submitted.reset();
                                    if(probe!=3) {
                                        expected.position.countries.at(0).front.reserve_unit=0;
                                        expected.position.countries.at(0).front.reserve_city=-1;
                                    }
                                    const auto before=stale;
                                    auto refused=settle(stale,f.defs);
                                    expect(std::get<MovementResult>(refused.action).status!=MovementStatus::applied &&
                                           expected==stale && before.position.tiles==stale.position.tiles &&
                                           before.battle_random.state()==stale.battle_random.state() &&
                                           before.platform_random.state()==stale.platform_random.state() &&
                                           before.strategy_random.state()==stale.strategy_random.state() && !stale.ai.submitted &&
                                           before.position.countries.at(0).last_command_instant==stale.position.countries.at(0).last_command_instant,
                                           "stale guard mutation or substitute move");
                                }
                            }
                            *state=cold(*state,f.defs);
                            entry.action=settle(*state,f.defs);
                        }
                        const auto& movement=std::get<MovementResult>(entry.action->action);
                        expect(movement.status==MovementStatus::applied && movement.path==mv.path &&
                               movement.path==(cavalry?std::vector<int>{15,16}:std::vector<int>{15,16,17}) &&
                               state->position.tiles==oracle_move.position.tiles && state->position.tiles[landing].unit->identity==f.intent.reserve &&
                               state->position.tiles[17].country==0 && !state->ai.followup,"guarded movement result");
                    }
                }
                expect(g==resumed && persistence::encode_game_save(g,1,f.defs)==persistence::encode_game_save(resumed,1,f.defs),
                       "continuous vs cold terminal bytes or RNG mismatch");
                store_checkpoint(branch+"-terminal",g,f.defs);
                if (!survived && !instant) {
                    const auto done=g;
                    bool empty=false;
                    try { (void)settle(g,f.defs); } catch(const std::invalid_argument&) { empty=true; }
                    expect(empty && done==g,"repeated settlement changed state");
                }
            }
        }
    }
}
}
