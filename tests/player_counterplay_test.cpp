#include "theater_belief_fixture.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/field_supply.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"

#include <cmath>
#include <iostream>
#include <set>
#include <tuple>

namespace {
using namespace ew4;
using namespace rules;
using namespace test_theater;

runtime::GameState two_fronts() {
    auto game = make_grid_state(28, 3, {34, 48});
    game.position.countries.at(1).ai_controlled = false;
    game.position.player_sector = 1;
    place_city(game, 0, 34, 0, 3, 0, 1);
    place_city(game, 0, 48, 0, 3, 1, 1);
    place_city(game, 1, 37, 0, 3);
    place_city(game, 1, 54, 0, 3);
    place_unit(game, 0, 33, 0, 130, 0);
    place_unit(game, 0, 47, 0, 130, 1);
    place_unit(game, 0, 41, 1, 200, 0);
    return game;
}

void test_coupled_dbn_cross_sector_inference(const CombatDefinitions &defs) {
    auto game = two_fronts();
    std::vector<std::uint8_t> mask(game.position.tiles.size(), 0);
    mask[37] = 1;
    const auto infer = [&] { return build_theater_belief_state(game.position, defs, game.battle, 0, mask); };
    const auto empty = infer();
    place_unit(game, 1, 37, 0, 320, 0);
    const auto mass = infer();
    const auto push = [](const TheaterBeliefState &b, int sector) {
        double total = 0, p = 0;
        for (const auto &h : b.hostile_strategies.at(1).hypotheses) {
            total += h.probability;
            if (h.push_sector == sector) p = h.probability;
        }
        expect(std::abs(total - 1) < 1e-10, "national posterior must normalize");
        return p;
    };
    expect(push(mass, 0) > push(empty, 0) && push(mass, 1) < push(empty, 1),
           "scouted front must explain away the alternative push");
    expect(mass.sector_beliefs[1].expected_hidden_strength < empty.sector_beliefs[1].expected_hidden_strength &&
               mass.sector_beliefs[1].upper_90_hidden_strength < empty.sector_beliefs[1].upper_90_hidden_strength,
           "sweeping A empty must raise unseen threat in B");
    expect(mass.hostile_strategies.at(1).fronts.at(1).marginal_allocation <
               empty.hostile_strategies.at(1).fronts.at(1).marginal_allocation,
           "B must lose a share of the same army budget");
    auto blind = defs;
    blind.ai_ablation.disable_dbn_belief = true;
    expect(build_theater_belief_state(game.position, blind, game.battle, 0, mask).hostile_strategies.empty(),
           "country DBN ablation must remove national coupling");
    std::cout << "Unobserved B massed/empty expected " << mass.sector_beliefs[1].expected_hidden_strength << "/"
              << empty.sector_beliefs[1].expected_hidden_strength << "\n";
}

int priority_front(const JointDecisionTrace &trace) {
    expect(trace.chosen() != nullptr, "expected executable orders");
    const auto &orders = trace.chosen()->directives;
    return std::max_element(orders.begin(), orders.end(),
                            [](const auto &a, const auto &b) { return a.priority < b.priority; })
        ->sector;
}

void test_player_feint_and_recon_re_pivot(const CombatDefinitions &defs) {
    auto game = two_fronts();
    // The player shows a single mobile corps on A's frontier. Its main body is three
    // line formations beyond the B garrison's sight radius. Neither fort can march.
    for (int tile : {33, 47})
        game.position.tiles[tile].unit->definition_index = 4;
    game.position.tiles[37].construction.reset();
    place_unit(game, 1, 36, 0, 120, 0);
    for (int tile : {53, 54, 55})
        place_unit(game, 1, tile, 0, 180, 1);
    auto sight = compute_theater_visibility(game.position, defs, 0);
    expect(sight[36] && !sight[53] && !sight[54] && !sight[55], "only the feint should be visible");
    const auto eval = [&] { return evaluate_theater_joint_tree(game.position, defs, game.battle, 0); };
    const auto feint = eval();
    expect(priority_front(feint) == 0, "AI must prioritize the visible feint");
    game.position.tiles[54].unit->strength += 50;
    game.position.tiles[54].installation = 1;
    const auto concealed = eval();
    expect(feint.info_set_hash == concealed.info_set_hash && feint.candidates == concealed.candidates &&
               feint.chosen_candidate_id == concealed.chosen_candidate_id,
           "hidden force changed the AI search");
    commit_theater_joint_candidate(game.position, defs, game.battle, 0, concealed);
    ++game.battle.round;
    place_unit(game, 0, 50, 1, 60, 1);
    game.position.tiles[50].unit->maximum_strength = 200;
    expect(compute_theater_visibility(game.position, defs, 0)[54] > 0, "scout must reveal the main force");
    auto decoy_only = game;
    for (int tile : {53, 54, 55})
        decoy_only.position.tiles[tile].unit.reset();
    const auto control = evaluate_theater_joint_tree(decoy_only.position, defs, decoy_only.battle, 0);
    const auto revealed = eval();
    const auto reserve_front = [&](const JointDecisionTrace &trace, std::uint64_t id) {
        for (const auto &d : trace.chosen()->directives)
            if (std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), id) != d.assigned_reserves.end())
                return site_sector(game.position, d.target);
        return -1;
    };
    const auto id = game.position.tiles[41].unit->identity;
    const auto old_sector = reserve_front(feint, id);
    const auto new_sector = reserve_front(revealed, id);
    std::cout << "Reserve #" << id << " actual destination sector before/after scouting " << old_sector << "/"
              << new_sector << '\n';
    expect(reserve_front(control, id) != 1, "scout movement alone must not produce the pivot");
    expect(old_sector == 0 && new_sector == 1 && priority_front(revealed) == 1,
           "scouting must redirect the previously committed reserve to the main force's geographic sector");
}

void test_supply_cut_and_flank_seam_counterplay(const CombatDefinitions &defs) {
    auto game = two_fronts();
    auto &board = game.position;
    // Production `city_industry` mode forbids physical consignments (`save_validation.cpp:70-72`);
    // supply is implicit via `settle_theater_support`. Place a friendly supply depot at tile 42
    // feeding unit 47 through the single-hex corridor 43..46 (disrupting city 48 and blocking flanks).
    expect(board.consignments.empty(), "city_industry mode must keep consignments empty");
    board.tiles[48].industry_disrupted = true;
    place_city(game, 0, 42, 0, 3, 1, 0);
    for (int tile = 43; tile <= 46; ++tile) {
        if (!board.tiles[tile].country) {
            board.tiles[tile].country = 0;
            board.countries.at(0).territory_order.push_back(tile);
        }
    }
    for (int tile : {15, 16, 17, 71, 72, 73}) board.tiles[tile].active = false;
    settle_theater_support(board, defs, 0);
    expect(board.tiles[47].unit->turns_isolated == 0 && board.tiles[47].unit->supply_cost >= 0,
           "intact implicit supply corridor must supply unit 47");
    const auto before = evaluate_theater_joint_tree(board, defs, game.battle, 0);
    // Player captures corridor choke tile 44, severing implicit field supply to unit 47.
    board.tiles[44].country = 1;
    std::erase(board.countries.at(0).territory_order, 44);
    board.countries.at(1).territory_order.push_back(44);
    place_unit(game, 1, 44, 0, 110, 1);
    settle_theater_support(board, defs, 0);
    expect(board.tiles[47].unit->turns_isolated > 0 && board.tiles[47].unit->supply_cost < 0,
           "player occupation of tile 44 must sever implicit supply");
    expect(board.consignments.empty(), "implicit supply cut must remain legal with zero consignments");
    const auto after = apply_theater_joint_plan(board, defs, game.battle, 0);
    const auto &d = board.countries.at(0).theater_directives.at(1);
    expect(before.chosen() != nullptr, "intact corridor needs executable orders");
    const auto &old = before.chosen()->directives;
    expect(
        std::none_of(old.begin(), old.end(), [](const auto &a) { return a.mission == FrontMission::restore_supply; }),
        "intact corridor should not trigger restoration");
    expect(d.mission == FrontMission::restore_supply && d.target == 44 && !d.assigned_reserves.empty(),
           "implicit supply cut must receive an actual reserve and restoration order targeting tile 44");
    expect(after.chosen()->nodes_evaluated > 1, "supply cut should be searched");

    // Negative control (P2-NEW-2): if fire on choke tile 44 severs supply while an unrelated enemy stands at
    // off-corridor tile 14, recapturing tile 14 CANNOT restore supply, so planner must NOT issue restore_supply 14.
    auto fire_decoy = two_fronts();
    auto &fboard = fire_decoy.position;
    fboard.tiles[48].industry_disrupted = true;
    place_city(fire_decoy, 0, 42, 0, 3, 1, 0);
    for (int tile = 43; tile <= 46; ++tile) {
        if (!fboard.tiles[tile].country) {
            fboard.tiles[tile].country = 0;
            fboard.countries.at(0).territory_order.push_back(tile);
        }
    }
    for (int tile : {15, 16, 17, 71, 72, 73}) fboard.tiles[tile].active = false;
    fboard.tiles[44].fire = 2;
    fboard.tiles[14].country = 1;
    fboard.countries.at(1).territory_order.push_back(14);
    place_unit(fire_decoy, 1, 14, 0, 100, 1);
    settle_theater_support(fboard, defs, 0);
    expect(fboard.tiles[47].unit->turns_isolated > 0 && fboard.tiles[47].unit->supply_cost < 0,
           "fire on choke tile 44 must isolate unit 47");
    (void)apply_theater_joint_plan(fboard, defs, fire_decoy.battle, 0);
    const auto &fd = fboard.countries.at(0).theater_directives.at(1);
    expect(!(fd.mission == FrontMission::restore_supply && fd.target == 14),
           "fire-induced supply cut must never falsely dispatch restore_supply to an off-corridor decoy enemy");

    // Negative test 2: Fire at 43 + visible enemy screener at 15 + visible enemy decoy at 16:
    // clearing 16 STILL leaves supply_cost == -1 due to visible screening penalty from 15!
    auto screen_decoy = two_fronts();
    auto &sboard = screen_decoy.position;
    sboard.tiles[48].industry_disrupted = true;
    place_city(screen_decoy, 0, 42, 0, 3, 1, 0);
    for (int tile = 43; tile <= 46; ++tile) {
        if (!sboard.tiles[tile].country) {
            sboard.tiles[tile].country = 0;
            sboard.countries.at(0).territory_order.push_back(tile);
        }
    }
    for (int tile : {71, 72, 73}) sboard.tiles[tile].active = false;
    place_unit(screen_decoy, 1, 15, 0, 110, 1); // Visible enemy screener on north detour
    place_unit(screen_decoy, 1, 16, 0, 110, 1); // Visible enemy blocker on north detour
    sboard.tiles[43].fire = 2;                 // Fire blocks direct corridor
    settle_theater_support(sboard, defs, 0);
    expect(sboard.tiles[47].unit->supply_cost < 0, "fire + visible screen must isolate unit 47");
    (void)apply_theater_joint_plan(sboard, defs, screen_decoy.battle, 0);
    const auto &sd = sboard.countries.at(0).theater_directives.at(1);
    expect(!(sd.mission == FrontMission::restore_supply && sd.target == 16),
           "must never dispatch restore_supply to tile 16 when visible screener 15 still keeps supply severed");
}

void test_ismcts_budget_scaling_and_zero_rng_pollution(const CombatDefinitions &defs) {
    auto game = two_fronts();
    place_unit(game, 1, 37, 0, 220, 0);
    place_unit(game, 1, 50, 0, 210, 1);
    const auto battle = game.battle_random.state();
    const auto platform = game.platform_random.state();
    const auto strategy = game.strategy_random.state();
    int prev_visits = 0, prev_expanded = 0;
    for (int budget : {32, 96, 256}) {
        JointSearchConfig config;
        config.max_node_budget = budget;
        const auto trace = evaluate_theater_joint_tree(game.position, defs, game.battle, 0, config);
        expect(trace.nodes_evaluated > prev_visits && trace.nodes_evaluated <= budget &&
                   trace.expanded_nodes > prev_expanded && trace.max_search_depth >= (budget >= 64 ? 4 : 3),
               "real visited and distinct expanded nodes and depth must scale");
        if (budget >= 96) {
            using Commitment = std::tuple<int, FrontMission, int, int, int, int, int, int, int, int,
                                          std::vector<std::uint64_t>, std::map<std::uint64_t, int>>;
            std::set<std::vector<Commitment>> plans;
            for (const auto& candidate : trace.candidates) {
                std::vector<Commitment> signature;
                signature.reserve(candidate.directives.size());
                for (const auto& d : candidate.directives) {
                    signature.emplace_back(d.sector, d.mission, d.target, d.priority,
                                           d.budget_floor.money, d.budget_floor.industry, d.budget_floor.food,
                                           d.committed_round, d.reviewed_round, d.lead_commander_id,
                                           d.assigned_reserves, d.reserve_departures);
                }
                std::sort(signature.begin(), signature.end());
                expect(plans.insert(std::move(signature)).second,
                       "Two root plans issue the exact same TheaterDirective commitments");
            }
            expect(std::any_of(trace.candidates.begin(), trace.candidates.end(),
                               [](const JointCandidate &c) {
                                   return c.label.starts_with("joint_missions_") && c.feasible && c.nodes_evaluated > 1;
                               }),
                   "progressive widening must search a legal combined mission and reserve assignment");
        }
        expect(game.battle_random.state() == battle && game.platform_random.state() == platform &&
                   game.strategy_random.state() == strategy,
               "search consumed game random state");
        std::cout << "budget=" << budget << " visits=" << trace.nodes_evaluated << " distinct=" << trace.expanded_nodes
                  << " draws=" << trace.determinizations_used << " depth=" << trace.max_search_depth << '\n';
        prev_visits = trace.nodes_evaluated;
        prev_expanded = trace.expanded_nodes;
    }
}

void test_allied_redeployment_and_enemy_samples(const CombatDefinitions& defs) {
    auto a = two_fronts();
    auto& ally = a.position.countries.emplace(2, CombatCountrySnapshot{1, true, 0.0f}).first->second;
    ally.territory_order = {30, 31, 52};
    for (int t : ally.territory_order) a.position.tiles[t].country = 2;
    place_unit(a, 2, 30, 0, 90, 0);
    const auto enemy = place_unit(a, 1, 54, 0, 180, 1);
    auto b = a;
    std::swap(b.position.tiles[30].unit, b.position.tiles[31].unit);
    const auto observe = [&](const auto& g) {
        const auto vis = compute_theater_visibility(g.position, defs, 0);
        return build_theater_belief_state(g.position, defs, g.battle, 0, vis);
    };
    const auto evaluate = [&](const auto& g) {
        return evaluate_theater_joint_tree(g.position, defs, g.battle, 0);
    };
    const CandidateDecision decision(0, true);
    const auto p = observe(a), q = observe(b);
    expect(p.info_set_hash != q.info_set_hash && !p.updated_contacts.contains(enemy) &&
           p.hostile_strategies == q.hostile_strategies && p.sector_beliefs == q.sector_beliefs,
           "An allied rear move must be visible without changing the opponent evidence");
    const auto va = compute_theater_visibility(a.position, defs, 0);
    const auto vb = compute_theater_visibility(b.position, defs, 0);
    expect(std::equal(va.begin(), va.end(), vb.begin(), [](auto i, auto j) { return (i > 0) == (j > 0); }),
           "Rear move changed the set of visible tiles");
    const auto x = evaluate(a), y = evaluate(b);
    expect(x.chosen() && y.chosen() && x.summaries == y.summaries && x.info_set_hash != y.info_set_hash,
           "Expected two distinct positions with the same local needs");
    auto committed = b.position;
    commit_theater_joint_candidate(committed, defs, b.battle, 0, x);
    expect(committed == b.position, "A decision from before the ally moved was committed");
    commit_theater_joint_candidate(committed, defs, b.battle, 0, y);
    expect(!committed.countries.at(0).theater_directives.empty(), "A fresh decision was rejected");

    std::swap(b.position.tiles[31].unit, b.position.tiles[52].unit);
    const auto revealed = observe(b);
    expect(revealed.updated_contacts.contains(enemy) && revealed.hostile_strategies != p.hostile_strategies &&
           evaluate(b).summaries != y.summaries, "An allied scout must still reveal the opposing force");
    expect(p.enemy_sample_seed == q.enemy_sample_seed && p.enemy_sample_seed != revealed.enemy_sample_seed,
           "Distinguish an observation change from a friendly move");
    expect(!CandidateDecision::built || (x.candidates == y.candidates && x.nodes_evaluated == y.nodes_evaluated &&
           x.chosen_candidate_id == y.chosen_candidate_id),
           "An allied move inside existing sight rerolled the same enemy hypotheses");
}

void test_coalition_morale(const CombatDefinitions& defs) {
    using namespace theater_joint_detail;
    const CandidateDecision scope(0, true);
    auto game = two_fronts();
    auto& board = game.position;
    auto& partner = board.countries.emplace(2, CombatCountrySnapshot{1, true, 0.0f}).first->second;
    partner.resources = {300, 100, 500};
    const auto allied = place_unit(game, 2, 52, 0, 130, 1);
    place_city(game, 2, 51, 0, 3, 2, 1);
    place_unit(game, 1, 53, 0, 110, 1);
    auto& signal = partner.theater_directives[1];
    signal = TheaterDirective{1, FrontMission::advance, 54, 80, {}, game.battle.round, game.battle.round, {allied}};
    const auto sector = [&] {
        const auto visible = compute_theater_visibility(board, defs, 0);
        const auto belief = build_theater_belief_state(board, defs, game.battle, 0, visible);
        const auto pool = collect_reserve_pool(board, defs, 0, visible, board.countries.at(0).theater_directives);
        theater_search::ReachabilityCache routes(board, defs, visible, 4);
        return build_sector_summaries(board, defs, game.battle, 0, pool, visible, belief, routes,
                                      *theater_connectivity(board)).at(1);
    };
    const auto ready = sector();
    expect(ready.coalition.target == 54 && ready.coalition.local_corps == board.tiles[47].unit->identity,
           "Expected a real local responder to an observed allied order");
    board.tiles[52].unit->morale = -3;
    expect(sector().coalition.target == (CandidateDecision::built ? -1 : 54),
           "An allied order alone cannot supply a mobile corps when the only participant is panicked");
    board.tiles[52].unit->morale = 0;
    for (int tile : {33, 47, 41}) board.tiles[tile].unit->morale = -3;
    const auto blocked = sector();
    expect(blocked.coalition.target == (CandidateDecision::built ? -1 : 54),
           "A panicked home unit cannot be credited with offensive support");
    expect(blocked.summary.own_units == ready.summary.own_units && blocked.summary.own_strength == ready.summary.own_strength &&
               blocked.summary.min_arrival_turns == (CandidateDecision::built ? 99 : 1),
           "Keep forces on the map but remove an unsupported arrival estimate");
    signal.mission = FrontMission::defend;
    signal.target = 51;
    expect(sector().coalition.target == (CandidateDecision::built ? -1 : 51),
           "An immobile unit cannot promise relief to another city");
    board.tiles[47].unit->morale = -2;
    const auto able = sector();
    expect(able.coalition.target == 51 && able.coalition.local_corps == board.tiles[47].unit->identity &&
               able.summary.min_arrival_turns < 99, "Low morale above panic still permits relief");
}

void test_coalition_orders(const CombatDefinitions& defs) {
    auto game = two_fronts();
    auto& board = game.position;
    auto& ally = board.countries.emplace(2, CombatCountrySnapshot{1, true, 0.0f}).first->second;
    ally.resources = {300, 100, 500};
    const auto allied_corps = place_unit(game, 2, 52, 0, 130, 1);
    place_city(game, 2, 51, 0, 3, 2, 1);
    place_unit(game, 1, 53, 0, 110, 1);
    const auto choose = [&] { return evaluate_theater_joint_tree(board, defs, game.battle, 0); };
    auto sends = [](const JointDecisionTrace& trace, FrontMission mission, int target) {
        expect(trace.chosen() != nullptr, "Partner needs executable orders");
        return std::any_of(trace.chosen()->directives.begin(), trace.chosen()->directives.end(),
            [&](const auto& d) { return d.sector == 1 && d.mission == mission && d.target == target &&
                                        !d.assigned_reserves.empty(); });
    };
    const auto base = choose();
    expect(!sends(base, FrontMission::defend, 51), "No pre-existing dispatch to the allied capital");
    if (!CandidateDecision::active(0))
        expect(!sends(base, FrontMission::advance, 54), "Keep the archived two-front control");
    // The enhanced plan can already attack the common objective on its
    // own. A changed label or a pre-existing deployment proves nothing.
    // Require a new, competing assignment to change hands in BOTH arms.
    std::set<std::uint64_t> elsewhere;
    for (const auto& d : base.chosen()->directives)
        if (d.sector == 0 && d.target != 54 && d.target != 51)
            elsewhere.insert(d.assigned_reserves.begin(), d.assigned_reserves.end());
    expect(!elsewhere.empty(), "Control must have a real alternative use for a reserve");
    const auto moved = [&](const JointDecisionTrace& plan, FrontMission mission, int target) {
        expect(sends(plan, mission, target), "The coalition change must reach an executable assignment");
        auto trial = board;
        commit_theater_joint_candidate(trial, defs, game.battle, 0, plan);
        const auto& country = trial.countries.at(0);
        const auto& dispatch = country.theater_directives.at(1);
        const auto& donor = country.theater_directives.at(0);
        expect(dispatch.mission == mission && dispatch.target == target &&
                   trial.countries.at(2).theater_directives == ally.theater_directives,
               "The receiver must commit its own order without changing the ally");
        return std::any_of(dispatch.assigned_reserves.begin(), dispatch.assigned_reserves.end(), [&](auto id) {
            return id != allied_corps && elsewhere.contains(id) &&
                   std::ranges::find(donor.assigned_reserves, id) == donor.assigned_reserves.end();
        });
    };
    TheaterDirective signal;
    signal.sector = 1;
    signal.target = 54;
    signal.mission = FrontMission::advance;
    signal.reviewed_round = signal.committed_round = game.battle.round;
    signal.assigned_reserves = {allied_corps};
    ally.theater_directives[1] = signal;
    expect(moved(choose(), FrontMission::advance, 54), "An allied commitment must change a competing allocation");
    auto& order = ally.theater_directives.at(1);
    order.mission = FrontMission::defend;
    order.target = 51;
    const auto relief = choose();
    expect(moved(relief, FrontMission::defend, 51), "A besieged allied capital must draw new reachable relief");
    auto committed = board;
    commit_theater_joint_candidate(committed, defs, game.battle, 0, relief);
    const auto& dispatch = committed.countries.at(0).theater_directives.at(1);
    expect(dispatch.target == 51 && !dispatch.assigned_reserves.empty() && committed.tiles[51].country == 2,
           "Committing relief must dispatch the partner's own corps to the allied city");

    const auto same_search = [](const JointDecisionTrace& a, const JointDecisionTrace& b) {
        return a.info_set_hash == b.info_set_hash && a.candidates == b.candidates &&
               a.chosen_candidate_id == b.chosen_candidate_id && a.nodes_evaluated == b.nodes_evaluated;
    };
    order.reviewed_round = game.battle.round - 2;
    expect(same_search(base, choose()), "An expired report must not draw relief");
    for (const auto status : {DiplomaticStatus::neutral, DiplomaticStatus::war}) {
        board.diplomacy[make_diplomatic_key(0, 2)].status = status;
        ally.theater_directives.clear();
        const auto unshared = choose();
        ally.theater_directives[1] = signal;
        expect(same_search(unshared, choose()), "Non-allied surge leaked into partner search");
        ally.theater_directives[1].mission = FrontMission::defend;
        ally.theater_directives[1].target = 51;
        expect(same_search(unshared, choose()), "Non-allied defense leaked into partner search");
    }
}

void test_shared_naval_objective(const CombatDefinitions& defs) {
    auto game = two_fronts();
    auto& board = game.position;
    auto& partner = board.countries.emplace(2, CombatCountrySnapshot{1, true, 0.0f}).first->second;
    partner.resources = {300, 100, 500};
    for (int tile = 48; tile <= 55; ++tile) {
        board.tiles[tile].terrain_id = 1;
        board.tiles[tile + board.grid.width].terrain_id = 1;
    }
    board.tiles[48].construction->type = 3;
    board.tiles[54].construction.reset();
    const auto own_ship = place_unit(game, 0, 50, 3, 130, 1);
    const auto allied_ship = place_unit(game, 2, 52, 3, 130, 1);
    place_unit(game, 1, 54, 3, 110, 1);
    const auto choose = [&] { return evaluate_theater_joint_tree(board, defs, game.battle, 0); };
    const auto base = choose();
    auto& order = partner.theater_directives[1];
    order.sector = 1;
    order.target = 54;
    order.mission = FrontMission::advance;
    order.reviewed_round = order.committed_round = game.battle.round;
    order.assigned_reserves = {allied_ship};
    expect(choose().candidates == base.candidates, "A lone escort's duel must not call in a coalition surge");
    place_unit(game, 2, 53, 3, 110, 1);
    order.assigned_reserves.clear();
    const auto uncommitted = choose();
    order.assigned_reserves = {allied_ship};
    const auto shared = choose();
    expect(shared.chosen() && uncommitted.chosen() && shared.chosen()->base_score > uncommitted.chosen()->base_score &&
           std::any_of(shared.chosen()->directives.begin(), shared.chosen()->directives.end(), [&](const auto& d) {
               return d.mission == FrontMission::advance && d.target == 54 &&
                      std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), own_ship) != d.assigned_reserves.end();
           }), "A shared visible naval objective must gain forward value backed by the partner's actual ship");

    order.target = 0;
    board.tiles[0].terrain_id = 1;
    expect(!compute_theater_visibility(board, defs, 0)[0], "The second naval objective must be unobserved");
    const auto empty = choose();
    place_unit(game, 1, 0, 3, 160, 0);
    const auto concealed = choose();
    expect(empty.candidates == concealed.candidates && empty.info_set_hash == concealed.info_set_hash &&
           empty.chosen_candidate_id == concealed.chosen_candidate_id,
           "An allied order must not reveal an unseen ship or its open-water ownership marker");
}

void test_dedup_preserves_distinct_priority_and_budget_floors(const CombatDefinitions& defs) {
    // Wave 10 (P1-2): Two feasible root plans with identical (sector, mission, target, reserves)
    // but different directive priorities or budget floors select different active fronts and settle
    // different theater allocations; root deduplication MUST preserve both!
    auto g = two_fronts();
    auto& b = g.position;
    auto& n = b.countries.at(0);
    n.resources.money = 200;
    n.resources.industry = 66;
    const auto first = evaluate_theater_joint_tree(b, defs, g.battle, 0);
    expect(first.chosen() != nullptr, "Initial round must select a feasible plan");
    commit_theater_joint_candidate(b, defs, g.battle, 0, first);
    n.resources.money = 201;
    n.resources.industry = 67;
    ++g.battle.round;
    const auto full = evaluate_theater_joint_tree(b, defs, g.battle, 0);
    const auto prior = std::find_if(full.candidates.begin(), full.candidates.end(), [](const JointCandidate& c) {
        return c.label == "maintain_prior_commitments";
    });
    expect(prior != full.candidates.end() && prior->feasible,
           "Feasible incumbent with distinct budget floors must not be dropped by root deduplication");

    // Wave 11 (P1-2 mutation-killing check): A prior commitment from round 1 and a fresh
    // proposal on round 7 that match on sector/mission/target/priority/budget_floor/reserves
    // differ in committed_round (1 vs 7), which changes stall-age replanning on future rounds.
    // Root deduplication MUST preserve BOTH candidates!
    auto aged_game = two_fronts();
    const auto seed_trace = evaluate_theater_joint_tree(aged_game.position, defs, aged_game.battle, 0);
    const auto tmpl = std::find_if(seed_trace.candidates.begin(), seed_trace.candidates.end(),
                                   [](const JointCandidate& c) { return c.label == "observed_objective_54"; });
    expect(tmpl != seed_trace.candidates.end() && tmpl->feasible,
           "observed_objective_54 template must be generated on two_fronts()");
    aged_game.battle.round = 7;
    for (auto d : tmpl->directives) {
        d.committed_round = 1;
        d.reviewed_round = 6;
        aged_game.position.countries.at(0).theater_directives[d.sector] = d;
    }
    const auto aged_trace = evaluate_theater_joint_tree(aged_game.position, defs, aged_game.battle, 0);
    const auto keep_prior = std::find_if(aged_trace.candidates.begin(), aged_trace.candidates.end(),
                                         [](const JointCandidate& c) { return c.label == "maintain_prior_commitments"; });
    const auto fresh_obj = std::find_if(aged_trace.candidates.begin(), aged_trace.candidates.end(),
                                        [](const JointCandidate& c) { return c.label == "observed_objective_54"; });
    expect(keep_prior != aged_trace.candidates.end() && keep_prior->feasible &&
               fresh_obj != aged_trace.candidates.end() && fresh_obj->feasible,
           "Root deduplication must preserve both committed_round=1 incumbent and committed_round=7 fresh proposal");
    int keep_sec1_round = -1;
    int fresh_sec1_round = -1;
    for (const auto& d : keep_prior->directives) {
        if (d.sector == 1) keep_sec1_round = d.committed_round;
    }
    for (const auto& d : fresh_obj->directives) {
        if (d.sector == 1) fresh_sec1_round = d.committed_round;
    }
    expect(keep_sec1_round == 1 && fresh_sec1_round == 7,
           "Preserved roots must carry their distinct committed_round timestamps (1 vs 7)");

    // Keep the distinction above even when the cloned template has an older commitment.
    auto trial = defs;
    auto& experiment = trial.ai_ablation.operator_trial;
    experiment.seat = 0;
    experiment.reset_changed_objective = true;
    const auto renewed = evaluate_theater_joint_tree(aged_game.position, trial, aged_game.battle, 0);
    const auto find_plan = [](const JointDecisionTrace& t, const char* name) -> const JointCandidate& {
        const auto it = std::find_if(t.candidates.begin(), t.candidates.end(),
                                     [name](const auto& c) { return c.label == name; });
        expect(it != t.candidates.end() && it->feasible, "Expected feasible objective");
        return *it;
    };
    expect(find_plan(renewed, "maintain_prior_commitments").directives == keep_prior->directives &&
               find_plan(renewed, "observed_objective_54").directives == fresh_obj->directives,
           "A fresh offer for the same goal and its incumbent must still be distinct");

    auto changed = two_fronts();
    changed.battle.round = 7;
    for (auto d : seed_trace.candidates.front().directives) {
        d.committed_round = 1;
        d.reviewed_round = 6;
        changed.position.countries.at(0).theater_directives[d.sector] = d;
    }
    const auto before = evaluate_theater_joint_tree(changed.position, defs, changed.battle, 0);
    const auto after = evaluate_theater_joint_tree(changed.position, trial, changed.battle, 0);
    const auto& old_offer = find_plan(before, "observed_objective_54");
    const auto& new_offer = find_plan(after, "observed_objective_54");
    auto expected = old_offer.directives;
    bool updated = false;
    for (auto& d : expected) {
        if (d.sector != 1) continue;
        const auto& previous = changed.position.countries.at(0).theater_directives.at(1);
        expect(d.target == 54 && previous.target != d.target && d.committed_round == 1 &&
                   d.reviewed_round == 7 && !d.assigned_reserves.empty(),
               "Fixture must reproduce unrelated inherited age");
        d.committed_round = 7;
        updated = true;
    }
    expect(updated && new_offer.directives == expected, "Only the changed objective must start at the current review");
    if constexpr (CandidateDecision::built) {
        const CandidateDecision decision(0, true);
        const auto current = evaluate_theater_joint_tree(changed.position, defs, changed.battle, 0);
        expect(find_plan(current, "observed_objective_54").directives == expected,
               "An enabled decision cannot inherit the commitment age of another target");
        const auto same = evaluate_theater_joint_tree(aged_game.position, defs, aged_game.battle, 0);
        expect(find_plan(same, "maintain_prior_commitments").directives == keep_prior->directives &&
               find_plan(same, "observed_objective_54").directives == fresh_obj->directives,
               "Retain incumbent and fresh offers on the same objective");
    }
    experiment.seat = 1;
    const auto peer = evaluate_theater_joint_tree(changed.position, trial, changed.battle, 0);
    expect(find_plan(peer, "observed_objective_54").directives == old_offer.directives, "Other seats keep legacy dates");
    experiment.seat = 0;
    commit_theater_joint_candidate(changed.position, trial, changed.battle, 0, after, &new_offer);
    const auto& assigned = changed.position.countries.at(0).theater_directives.at(1);
    bool found_reserve = false;
    for (const auto& cell : changed.position.tiles) {
        if (!cell.unit || cell.unit->identity != assigned.assigned_reserves.at(0)) continue;
        const auto order = directive_front_order(changed.position, trial, 0, *cell.unit);
        expect(order && order->target == 54 && order->issued_round == 7 && order->reviewed_round == 7,
               "Tactical consumer must receive the changed objective's actual age");
        found_reserve = true;
    }
    expect(found_reserve, "Changed objective must have a live consumer");

    // Wave 13 (P3-1 mutation-killing matrix): Every single one of the 12 elements in CommitmentKey
    // (all 10 TheaterDirective members including reviewed_round and reserve_departures) MUST keep
    // distinct plans separate, while an exact duplicate collapses and a feasible duplicate replaces
    // an infeasible one.
    {
        auto make_base = []() {
            JointCandidate c{};
            c.label = "base";
            c.feasible = true;
            TheaterDirective d{};
            d.sector = 1;
            d.mission = FrontMission::advance;
            d.target = 54;
            d.priority = 80;
            d.budget_floor = ResourceAmounts{60, 20, 10};
            d.committed_round = 1;
            d.reviewed_round = 6;
            d.lead_commander_id = 4;
            d.assigned_reserves = {101};
            d.reserve_departures = {{101, 2}};
            c.directives.push_back(std::move(d));
            return c;
        };
        std::vector<JointCandidate> batch;
        auto inf_base = make_base();
        inf_base.label = "infeasible_base";
        inf_base.feasible = false;
        batch.push_back(inf_base);         // replaced by feasible base
        batch.push_back(make_base());      // feasible base (1)
        batch.push_back(make_base());      // exact duplicate -> collapsed
        auto push_mut = [&](const char* name, auto fn) {
            auto m = make_base();
            m.label = name;
            fn(m.directives[0]);
            batch.push_back(std::move(m));
        };
        push_mut("sector", [](TheaterDirective& d) { d.sector = 2; });
        push_mut("mission", [](TheaterDirective& d) { d.mission = FrontMission::defend; });
        push_mut("target", [](TheaterDirective& d) { d.target = 55; });
        push_mut("priority", [](TheaterDirective& d) { d.priority = 81; });
        push_mut("money", [](TheaterDirective& d) { d.budget_floor.money = 61; });
        push_mut("industry", [](TheaterDirective& d) { d.budget_floor.industry = 21; });
        push_mut("food", [](TheaterDirective& d) { d.budget_floor.food = 11; });
        push_mut("committed_round", [](TheaterDirective& d) { d.committed_round = 2; });
        push_mut("reviewed_round", [](TheaterDirective& d) { d.reviewed_round = 7; });
        push_mut("lead_commander_id", [](TheaterDirective& d) { d.lead_commander_id = 5; });
        push_mut("assigned_reserves", [](TheaterDirective& d) { d.assigned_reserves = {102}; });
        push_mut("reserve_departures", [](TheaterDirective& d) { d.reserve_departures[101] = 3; });

        const auto kept = theater_search::deduplicate_root_candidates(std::move(batch));
        expect(kept.size() == 13,
               "Single-field variations across all 10 TheaterDirective members must all survive deduplication (1 base + 12 mutations = 13)");
        expect(kept[0].feasible && kept[0].label == "base",
               "Feasible duplicate must replace earlier infeasible duplicate");
    }
}
} // namespace

int main() {
    try {
        const auto defs = make_defs();
        test_coupled_dbn_cross_sector_inference(defs);
        test_player_feint_and_recon_re_pivot(defs);
        test_supply_cut_and_flank_seam_counterplay(defs);
        test_ismcts_budget_scaling_and_zero_rng_pollution(defs);
        test_allied_redeployment_and_enemy_samples(defs);
        test_coalition_morale(defs);
        test_coalition_orders(defs);
        test_shared_naval_objective(defs);
        if constexpr (CandidateDecision::built) {
            const CandidateDecision active(0, true);
            test_coalition_orders(defs);
            test_shared_naval_objective(defs);
        }
        test_dedup_preserves_distinct_priority_and_budget_floors(defs);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
