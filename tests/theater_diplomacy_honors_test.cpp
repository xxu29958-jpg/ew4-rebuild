#include "persistence/game_save.hpp"
#include "runtime/battle_messages.hpp"
#include "persistence/save_validation.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/ai_execution.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/attack_targets.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/battle_turn.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/movement_action.hpp"
#include "rules/strategy_random.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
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
    d.armies.push_back({0, ArmyCategory::infantry, 0, 22, 28, 0, 1, 1, 160, 8, 5});
    d.armies.push_back({6, ArmyCategory::cavalry, 0, 26, 32, 0, 1, 1, 180, 12, 6});
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.construction_income[0] = {{20, 4, 0}, {30, 8, 0}, {45, 12, 0}, {60, 16, 0}};
    d.construction_income[3] = {{15, 5, 0}, {25, 10, 0}};
    d.capital_tax[0] = 40;
    d.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    d.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    d.army_sets["fra"][{0, 0}] = {0};
    d.army_sets["fra"][{6, 0}] = {1};
    d.army_sets["gbr"][{0, 0}] = {0};
    d.army_sets["others"][{0, 0}] = {0};
    d.army_sets["others"][{6, 0}] = {1};
    d.commanders[101] = CommanderDefinition{{1, 8, 0, 0}};
    d.commanders[102] = CommanderDefinition{{3, 32, 0, 0}};
    return d;
}

runtime::GameState make_diplomacy_state() {
    runtime::GameState s;
    s.content_id = "diplomacy-honors-test/v1";
    s.position.grid = {24, 4};
    s.position.tiles.resize(96);
    s.position.city_industry = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 1, 30, 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24};
    s.position.player_sector = 0;
    s.bounds = {0, 0, 24, 4};

    CombatCountrySnapshot fra{1, false, 0.0f};
    fra.name = "fra";
    fra.army_country_name = "fra";
    fra.resources = {360, 120, 500};

    CombatCountrySnapshot aus{2, true, 0.0f};
    aus.name = "aus";
    aus.army_country_name = "aus";
    aus.resources = {300, 100, 500};

    CombatCountrySnapshot gbr{2, true, 0.0f};
    gbr.name = "gbr";
    gbr.army_country_name = "gbr";
    gbr.resources = {320, 110, 450};

    CombatCountrySnapshot hai{2, true, 0.0f};
    hai.name = "hai";
    hai.army_country_name = "others";
    hai.resources = {85, 35, 220};

    s.position.countries.emplace(0, fra);
    s.position.countries.emplace(1, aus);
    s.position.countries.emplace(2, gbr);
    s.position.countries.emplace(3, hai);

    s.position.geographic_sectors.resize(96);
    for (int i = 0; i < 96; ++i) {
        auto& tile = s.position.tiles[i];
        tile.active = true;
        tile.terrain_id = 0;
        tile.movement_cost = 2;
        const int d0 = s.position.grid.distance(i, s.battle.command_centers[0]);
        const int d1 = s.position.grid.distance(i, s.battle.command_centers[1]);
        const int d2 = s.position.grid.distance(i, s.battle.command_centers[2]);
        s.position.geographic_sectors[i] = static_cast<std::uint8_t>(
            (d0 <= d1 && d0 <= d2) ? 0 : (d1 <= d2 ? 1 : 2));
    }
    return s;
}

std::uint64_t add_unit(runtime::GameState& s, int country, int tile, std::size_t def_idx, int strength, int sector) {
    auto& cell = s.position.tiles.at(tile);
    cell.country = country;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
    CombatUnitSnapshot u{};
    u.definition_index = def_idx;
    u.strength = strength;
    u.maximum_strength = strength;
    u.movement = def_idx == 1 ? 12 : 8;
    u.identity = allocate_unit_identity(s.position);
    u.command_sector = sector;
    cell.unit = u;
    return u.identity;
}

void add_city(runtime::GameState& s, int country, int tile, int level, int capital_id = -1, int objective = 0) {
    auto& cell = s.position.tiles.at(tile);
    cell.country = country;
    cell.construction = ConstructionSnapshot{0, level, capital_id, false, 0};
    cell.objective = objective;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
}

void test_strategy_random_isolation_and_bounded_floor() {
    StrategyRandom sr(1805);
    const BattleRandom br_before(77);
    const PlatformRandom pr_before(88);
    BattleRandom br = br_before;
    PlatformRandom pr = pr_before;

    std::vector<StrategyRandom::BoundedFloorOption> opts = {
        {1, 70, true},
        {2, 20, true},
        {3, 10, true},
        {4, 500, false},
    };
    std::set<int> chosen;
    for (int i = 0; i < 250; ++i) {
        const int pick = sr.choose_with_bounded_floor(opts, 80);
        expect(pick != 4, "Bounded-floor dice must never select an infeasible option");
        expect(pick >= 1 && pick <= 3, "Bounded-floor dice returned unexpected option");
        chosen.insert(pick);
    }
    expect(chosen.size() == 3, "Bounded-floor dice failed to preserve non-zero tail exploration");
    expect(br.state() == br_before.state(), "StrategyRandom mutated BattleRandom");
    expect(pr.state().words == pr_before.state().words && pr.state().rear == pr_before.state().rear,
           "StrategyRandom mutated PlatformRandom");

    const auto defs = make_defs();
    std::set<std::pair<OpeningDoctrine, int>> distinct_openings;
    for (std::uint64_t seed : {1805ULL, 1806ULL, 1812ULL, 1815ULL, 9999ULL}) {
        auto s = make_diplomacy_state();
        add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
        add_unit(s, 0, 11 + 1 * 24, 0, 140, 1);
        add_unit(s, 0, 20 + 1 * 24, 0, 140, 2);
        add_city(s, 1, 12 + 1 * 24, 2);
        add_city(s, 2, 21 + 1 * 24, 2);
        add_city(s, 3, 22 + 1 * 24, 1);
        s.strategy_random.seed(seed);
        initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
        distinct_openings.emplace(s.position.countries.at(0).opening_doctrine,
                                  s.position.countries.at(0).strategic_bias_sector);
    }
    expect(distinct_openings.size() >= 2, "Expected distinct multi-seed opening doctrines or theater biases");
}

void test_diplomatic_contact_identity() {
    const auto defs = make_defs();
    auto trial = defs;
    trial.ai_ablation.operator_trial.seat = 2;
    trial.ai_ablation.operator_trial.ignore_relocated_contacts = true;
    auto other = trial;
    other.ai_ablation.operator_trial.seat = 1;
    auto g = make_diplomacy_state();
    add_city(g, 2, 26, 3);
    add_city(g, 1, 35, 3);
    add_city(g, 0, 44, 3);
    const auto id = add_unit(g, 0, 30, 0, 100, 0);
    const auto unseen = add_unit(g, 0, 45, 0, 100, 0);
    g.position.tiles[31].country = 0;
    g.position.countries.at(0).territory_order.push_back(31);
    initialize_theater_diplomacy(g.position, defs, g.battle, g.strategy_random);
    const auto vis = compute_theater_visibility(g.position, defs, 2);
    expect(vis[30] && !vis[31] && !vis[45] && g.position.grid.distance(35, 31) == 4 &&
               g.position.grid.distance(35, 30) == 5, "Only the old sighting can threaten the ally");
    auto decide = [&](const CombatDefinitions& config, int round, std::uint64_t remembered, int strength, int seed) {
        auto s = g;
        s.battle.round = round;
        s.position.tiles[45].unit->strength = strength;
        auto& contacts = s.position.countries.at(2).observed_contacts;
        if (remembered) contacts[remembered] = TheaterContact{0, 31, 100, 1};
        const auto prior = contacts;
        s.strategy_random.seed(seed);
        evaluate_theater_diplomacy(s.position, config, s.battle, 2, &s.strategy_random, &s.ai);
        expect(contacts == prior && s.battle_random.state() == g.battle_random.state() &&
               s.platform_random.state() == g.platform_random.state(), "Observing strength must not update memory or combat RNG");
        return std::pair{s.strategy_random.state(), s.position.diplomatic_events};
    };
    bool saw_aid = false;
    for (int seed = 1; seed <= 32; ++seed) {
        const auto clean = decide(defs, 2, 0, 100, seed);
        const auto duplicate = decide(defs, 2, id, 100, seed);
        expect(duplicate.first != clean.first && duplicate == decide(other, 2, id, 100, seed),
               "A stale location should reproduce the extra diplomatic draw only outside the trial");
        saw_aid |= duplicate.second != clean.second;
        expect(decide(trial, 2, id, 100, seed) == clean && decide(trial, 2, id, 12, seed) == clean,
               "Known movement removes the former threat regardless of hidden strength");
        expect(decide(trial, 2, unseen, 100, seed) == duplicate &&
               decide(trial, 5, unseen, 100, seed).first != decide(trial, 5, 0, 100, seed).first &&
               decide(trial, 6, unseen, 100, seed) == decide(trial, 6, 0, 100, seed),
               "A different identity is credible for four rounds only");
    }
    expect(saw_aid, "Stale threat must affect an actual decision for at least one seed");
    if constexpr (CandidateDecision::built) {
        // Enter from a different sovereign. A delegated human and an AI end
        // their turns through the same authoritative transition.
        const auto enter = [&](bool human, bool stale) {
            auto s = g;
            s.turn.current_country = 1;
            s.position.countries.at(1).ai_controlled = !human;
            s.position.delegated_turn = human;
            s.battle.round = 2;
            s.strategy_random.seed(17);
            if (stale) s.position.countries.at(2).observed_contacts[id] = TheaterContact{0, 31, 100, 1};
            const CandidateDecision previous(1, !human);
            advance_battle_turn(s.position, defs, s.battle, s.turn, s.battle_random, &s.strategy_random);
            expect(s.turn.current_country == 2 && !CandidateDecision::active(2) &&
                   CandidateDecision::active(1) == !human, "Incoming national review leaked its context");
            return std::pair{s.strategy_random.state(), s.position.diplomatic_events};
        };
        for (bool human : {false, true})
            expect(enter(human, false) == enter(human, true), "A relocated visible contact was counted twice at turn start");
    }
}

void test_strategic_review_counts_own_forces() {
    const auto defs = make_defs();
    auto trial = defs;
    trial.ai_ablation.operator_trial.seat = 2;
    trial.ai_ablation.operator_trial.review_owned_formations = true;
    auto base = make_diplomacy_state();
    base.position.countries.at(2).name = "minor";
    base.position.countries.at(2).army_country_name = "others";
    add_city(base, 2, 26, 2);
    add_city(base, 1, 44, 2);
    for (int tile = 0; tile < 15; ++tile) {
        base.position.tiles[tile].country = 2;
        base.position.countries.at(2).territory_order.push_back(tile);
    }
    for (int tile = 0; tile < 5; ++tile) add_unit(base, 2, tile, 0, 100, 0);
    initialize_theater_diplomacy(base.position, defs, base.battle, base.strategy_random);
    base.battle.round = 16;
    base.position.countries.at(2).doctrine_committed_round = 1;
    auto guest = base, sixth = base, abroad = base;
    add_unit(guest, 2, 5, 0, 100, 0);
    set_guest_country(guest.position, 5, 1);
    add_unit(sixth, 2, 5, 0, 100, 0);
    add_unit(abroad, 1, 45, 0, 100, 0);
    set_guest_country(abroad.position, 45, 2);
    const auto review = [](runtime::GameState s, const CombatDefinitions& cfg, int seed) {
        s.strategy_random.seed(seed);
        evaluate_theater_diplomacy(s.position, cfg, s.battle, 2, &s.strategy_random, &s.ai);
        const auto& n = s.position.countries.at(2);
        expect(n.doctrine_committed_round == 16, "Fixture must run a full strategic review");
        return n.opening_doctrine;
    };
    bool distinct = false;
    for (int seed = 1; seed <= 64; ++seed) {
        const auto five = review(base, defs, seed);
        const auto six = review(sixth, defs, seed);
        distinct |= five != six;
        expect(review(guest, defs, seed) == six && review(abroad, defs, seed) == five,
               "Legacy territorial count must reproduce guest and foreign-post errors");
        expect(review(guest, trial, seed) == five && review(abroad, trial, seed) == six &&
               review(base, trial, seed) == five && review(sixth, trial, seed) == six,
               "Stationing cannot change the force-count prior for a sovereign army");
    }
    expect(distinct, "Require seeds distinguishing five formations from six");
    if constexpr (CandidateDecision::built) {
        const auto enter = [&](runtime::GameState s, int seed) {
            s.turn.current_country = 2;
            s.strategy_random.seed(seed);
            begin_battle_turn(s.position, defs, s.battle, s.turn, s.battle_random, &s.strategy_random);
            const auto& side = s.position.countries.at(2);
            expect(side.doctrine_committed_round == 16, "Expected an opening review");
            return side.opening_doctrine;
        };
        bool distinguishes = false;
        for (int seed = 1; seed <= 64; ++seed) {
            const auto five = enter(base, seed);
            const auto six = enter(sixth, seed);
            distinguishes |= five != six;
            expect(enter(guest, seed) == five && enter(abroad, seed) == six,
                   "Opening review confused a guest with a national formation");
        }
        expect(distinguishes, "Opening review must distinguish the fixture sizes");
    }
}

void test_atomic_diplomatic_change_and_cache() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 1, 12 + 1 * 24, 2, -1, 1);
    add_city(s, 2, 20 + 1 * 24, 2, -1, 1);
    add_city(s, 3, 22 + 1 * 24, 1);
    add_unit(s, 0, 10 + 1 * 24, 0, 150, 1); // Adjacent to both tile 11 and tile 12.
    add_unit(s, 1, 11 + 1 * 24, 0, 120, 1);
    add_unit(s, 2, 9 + 1 * 24, 0, 120, 1);  // Adjacent enemy GBR at tile 9.
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);

    expect(countries_hostile(s.position, 0, 1), "Expected initial FRA-AUS war");
    expect(countries_hostile(s.position, 0, 2), "Expected initial FRA-GBR war");
    const auto initial_targets = attack_targets(s.position, defs, 10 + 1 * 24);
    expect(std::find(initial_targets.begin(), initial_targets.end(), 11 + 1 * 24) != initial_targets.end(),
           "Expected AUS unit targetable before truce");
    expect(std::find(initial_targets.begin(), initial_targets.end(), 9 + 1 * 24) != initial_targets.end(),
           "Expected GBR unit targetable before truce");

    auto& fra = s.position.countries.at(0);
    fra.front = {FrontMission::advance, 12 + 1 * 24, 1, 1, 1};
    fra.theater_directives[1] = {1, FrontMission::advance, 12 + 1 * 24, 80, {}, 1, 1, {}};
    fra.theater_directives[2] = {2, FrontMission::advance, 20 + 1 * 24, 70, {}, 1, 1, {}};
    s.ai.submitted = AiCommand{AiCommandKind::attack, 0, -1, 10 + 1 * 24, 11 + 1 * 24, 0, false};
    s.ai.followup = AiFollowup{AiCommandKind::attack, -1, 10 + 1 * 24, 11 + 1 * 24, 0};

    expect(apply_diplomatic_change(s.position, defs, &s.ai, 0, 1, DiplomaticStatus::truce, 2, "danube_truce", 4),
           "Truce transition should succeed");
    expect(!countries_hostile(s.position, 0, 1), "FRA-AUS must no longer be hostile under truce");
    expect(countries_hostile(s.position, 0, 2), "Third-party FRA-GBR war must stay intact");
    expect(!fra.theater_directives.contains(1), "Offensive directive targeting truce partner must be purged");
    expect(fra.theater_directives.contains(2), "Directive targeting active war enemy GBR must survive");
    expect(!s.ai.submitted.has_value() && !s.ai.followup.has_value(),
           "Pending AI attack against truce partner must be cleared atomically");
    const auto truce_targets = attack_targets(s.position, defs, 10 + 1 * 24);
    expect(std::find(truce_targets.begin(), truce_targets.end(), 11 + 1 * 24) == truce_targets.end(),
           "Truce partner must disappear from attack_targets");
    expect(std::find(truce_targets.begin(), truce_targets.end(), 9 + 1 * 24) != truce_targets.end(),
           "Active enemy GBR must remain targetable after AUS truce");

    // Advancing round to expiry (round 4) converts truce to neutral automatically.
    s.battle.round = 4;
    evaluate_theater_diplomacy(s.position, defs, s.battle, 0, &s.strategy_random, &s.ai);
    expect(diplomatic_status(s.position, 0, 1) == DiplomaticStatus::neutral,
           "Expired truce should transition cleanly to neutral");
    expect(s.position.diplomatic_events.size() >= 2, "Diplomatic transitions should log events");
}

runtime::GameState aid_scenario(const CombatDefinitions& defs) {
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 1, 11 + 1 * 24, 2);
    add_city(s, 2, 18 + 1 * 24, 3, 2, 1);
    add_city(s, 3, 22 + 1 * 24, 1);
    add_unit(s, 2, 19 + 1 * 24, 0, 140, 2);
    add_unit(s, 3, 22 + 1 * 24, 0, 110, 2);
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    allocate_theater_income(s.position, defs, 2, s.position.countries.at(2).resources, true);
    allocate_theater_income(s.position, defs, 3, s.position.countries.at(3).resources, true);

    return s;
}

void test_expired_aid_processing_order() {
    const auto defs = make_defs();
    auto trial = defs;
    auto& op = trial.ai_ablation.operator_trial;
    op.seat = 2;
    op.reconsider_expired_aid = true;
    auto other = trial;
    other.ai_ablation.operator_trial.seat = 1;

    auto start = aid_scenario(defs);
    start.battle.round = 1;
    expect(grant_diplomatic_aid(start.position, 2, 3, {1, 1, 0}, 1, 1, "expiry_control"),
           "Set up a one-round pledge");
    start.battle.round = 2;
    auto recurring = start;
    recurring.position.diplomacy.at(make_diplomatic_key(2, 3)).aid_until_round = 2;
    auto human = start;
    human.position.countries.at(2).ai_controlled = false;
    auto run = [](runtime::GameState state, const CombatDefinitions& policy, int seed, bool clear_first) {
        state.strategy_random.seed(seed);
        if (clear_first)
            evaluate_theater_diplomacy(state.position, policy, state.battle, 0, nullptr, nullptr);
        evaluate_theater_diplomacy(state.position, policy, state.battle, 2, &state.strategy_random, &state.ai);
        return state;
    };
    auto totals = [](const runtime::GameState& state) {
        ResourceAmounts all{};
        for (const auto& [id, country] : state.position.countries) {
            (void)id;
            all.money += country.resources.money;
            all.industry += country.resources.industry;
            all.food += country.resources.food;
        }
        return all;
    };
    bool witnessed_difference = false;
    for (int seed = 1; seed <= 64; ++seed) {
        const auto first = run(start, defs, seed, false);
        const auto late = run(start, defs, seed, true);
        const auto candidate = run(start, trial, seed, false);
        witnessed_difference |= first.position.diplomatic_events != late.position.diplomatic_events;
        expect(candidate == late && candidate == run(start, trial, seed, true),
               "Expired record cleanup order must not change AI settlement, diplomacy or RNG");
        expect(totals(candidate) == totals(start) && candidate.battle_random.state() == start.battle_random.state() &&
                   candidate.platform_random.state() == start.platform_random.state(),
               "A fresh offer must preserve resources, battle and platform RNG");
        expect(first == run(start, other, seed, false) &&
                   run(human, defs, seed, false) == run(human, trial, seed, false),
               "Unselected donors and human decisions must retain the original policy");
        expect(run(recurring, defs, seed, false) == run(recurring, trial, seed, false),
               "An active pledge must retain its original payment and decision order");
    }
    expect(witnessed_difference, "The expiry fixture must distinguish the two legacy cleanup orders");
}

void test_full_aid_recipient_does_not_consume_diplomacy() {
    const auto defs = make_defs();
    auto fixture = aid_scenario(defs);
    fixture.battle.round = 3;
    expect(apply_diplomatic_change(fixture.position, defs, nullptr, 2, 1, DiplomaticStatus::military_access,
                                   2, "fixture_access"), "Prepare a possible alliance");
    auto trial = defs;
    auto& op = trial.ai_ablation.operator_trial;
    expect(!op.filter_full_recipient, "Aid capacity trial must default off");
    op.seat = 2;
    op.filter_full_recipient = true;
    auto peer = trial;
    peer.ai_ablation.operator_trial.seat = 1;
    auto run = [&](const CombatDefinitions& policy, int seed, int money, int industry, int pressure) {
        auto state = fixture;
        auto& ally = state.position.countries.at(3);
        ally.resources.money = money;
        ally.resources.industry = industry;
        ally.morale_pressure = pressure;
        state.strategy_random.seed(seed);
        evaluate_theater_diplomacy(state.position, policy, state.battle, 2, &state.strategy_random, &state.ai);
        // Normalize the sole changed input in the no-pressure comparison.
        state.position.countries.at(3).morale_pressure = 1;
        return state;
    };
    for (const int room_money : {0, 1}) {
        const int room_industry = 1 - room_money;
        auto branch = fixture;
        auto& recipient = branch.position.countries.at(3).resources;
        recipient.money = 9999 - room_money;
        recipient.industry = 9999 - room_industry;
        const auto before = branch.position.countries.at(2).resources;
        expect(grant_diplomatic_aid(branch.position, 2, 3, {1, 1, 0}, 3, 1, "capacity_control"),
               "One remaining resource slot must allow a partial transfer");
        const auto& after = branch.position.countries.at(2).resources;
        expect(before.money - after.money == room_money && before.industry - after.industry == room_industry &&
                   recipient.money == 9999 && recipient.industry == 9999,
               "Direct payment must conserve the capped amounts");
    }
    for (int seed = 1; seed <= 64; ++seed) {
        const auto old = run(defs, seed, 9999, 9999, 1);
        const auto full = run(trial, seed, 9999, 9999, 1);
        const auto control = run(defs, seed, 9999, 9999, 0);
        expect(full == control && old == run(peer, seed, 9999, 9999, 1),
               "A full ally must consume no extra draw in the donor trial and leave unrelated seats alone");
        expect(full.position.countries.at(2).resources == fixture.position.countries.at(2).resources &&
                   full.battle_random.state() == fixture.battle_random.state() &&
                   full.platform_random.state() == fixture.platform_random.state(),
               "Zero-capacity aid must not debit the donor or consume settlement RNG");
        for (const int room_money : {0, 1}) {
            const int room_industry = 1 - room_money;
            const auto base = run(defs, seed, 9999 - room_money, 9999 - room_industry, 1);
            expect(base == run(trial, seed, 9999 - room_money, 9999 - room_industry, 1),
                   "A one-resource partial grant must remain available and deterministic");
            const auto& paid = base.position.countries.at(2).resources;
            const auto& initial = fixture.position.countries.at(2).resources;
            if (paid == initial) continue;
            const auto& received = base.position.countries.at(3).resources;
            expect(initial.money - paid.money == room_money && initial.industry - paid.industry == room_industry &&
                       received.money == 9999 && received.industry == 9999,
                   "Actual grant must conserve both resources at capacity");
        }
    }
}

void test_conserved_aid_and_multiround_schedule() {
    const auto defs = make_defs();
    auto s = aid_scenario(defs);
    const int total_m_before =
        s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money;
    const int total_i_before =
        s.position.countries.at(2).resources.industry + s.position.countries.at(3).resources.industry;

    // Identical board, historical doctrines, battle RNG and platform RNG. Change only
    // the strategy draw and measure the debit and matching payment actually settled.
    std::set<int> receipts;
    for (int seed = 1; seed <= 64; ++seed) {
        auto branch = s;
        branch.strategy_random.seed(seed);
        evaluate_theater_diplomacy(branch.position, defs, branch.battle, 2, &branch.strategy_random, &branch.ai);
        const int paid = s.position.countries.at(2).resources.money - branch.position.countries.at(2).resources.money;
        expect(branch.battle_random.state() == s.battle_random.state() && branch.platform_random.state() == s.platform_random.state(),
               "National choice cannot consume battle or platform RNG");
        int credited = 0;
        for (int partner : {0, 1, 3})
            credited += branch.position.countries.at(partner).resources.money - s.position.countries.at(partner).resources.money;
        expect(paid == credited && paid >= 0, "Strategy branch must settle real matching financial entries");
        receipts.insert(paid);
    }
    expect(receipts.contains(0) && *receipts.rbegin() > 0, "Strategy RNG alone must change whether coalition aid is paid");

    s.battle.round = 2;
    expect(grant_diplomatic_aid(s.position, 2, 3, {25, 8, 0}, 2, 3, "caribbean_subsidy"),
           "Allied subsidy GBR->HAI must succeed");
    const auto& gbr = s.position.countries.at(2);
    const auto& hai = s.position.countries.at(3);
    expect(gbr.resources.money + hai.resources.money == total_m_before, "Money must be strictly conserved");
    expect(gbr.resources.industry + hai.resources.industry == total_i_before, "Industry must be strictly conserved");
    expect(hai.sector_budgets.at(2).money >= 25 && hai.sector_budgets.at(2).industry >= 8,
           "Recipient focus theater must receive credited subsidy");

    const auto key = make_diplomatic_key(2, 3);
    expect(s.position.diplomacy.at(key).aid_until_round == 4, "3-round subsidy from round 2 ends round 4");
    validate_game_state(s, defs);

    if (CandidateDecision::built) {
        auto gone = s;
        transfer_defeated_country(gone.position, 3, 0);
        gone.battle.round = 3;
        expect(country_is_defeated(gone.position, 3), "A defeated ally cannot receive a second instalment");
        auto away = gone;
        add_unit(away, 2, 44, 0, 110, 2);
        set_guest_country(away.position, 44, 3);
        away.position.countries.at(3).survival_mode = 2;
        expect(away.position.countries.at(3).territory_order.empty() && !country_is_defeated(away.position, 3),
               "A visiting formation keeps the allied recipient alive");

        const CandidateDecision donor(2, true);
        auto no_pledge = gone;
        auto& prior = no_pledge.position.diplomacy.at(key);
        prior.aid_donor = prior.aid_recipient = -1;
        prior.aid_until_round = 0;
        prior.aid_commitment = {};
        const auto review = [&](runtime::GameState& state) {
            evaluate_theater_diplomacy(state.position, defs, state.battle, 2, nullptr, nullptr);
        };
        auto pending = gone;
        const auto enter_donor = [&](runtime::GameState state) {
            state.turn.current_country = 1;
            state = decode_game_save(encode_game_save(state, 1, defs), state.content_id, defs).state;
            advance_battle_turn(state.position, defs, state.battle, state.turn, state.battle_random, &state.strategy_random);
            expect(state.turn.current_country == 2, "Diplomacy must run for the incoming seat");
            return state;
        };
        expect(enter_donor(pending) == enter_donor(no_pledge), "Cold turn start paid a defeated ally");
        review(gone);
        expect(gone == no_pledge, "Defeat must cancel aid without debits, credits, trust or merit");
        expect(!grant_diplomatic_aid(gone.position, 2, 3, {25, 8, 0}, 3, 1, "late_payment") &&
                   gone == no_pledge, "Direct payment must also reject a defeated recipient");
        for (auto* state : {&pending, &no_pledge})
            evaluate_theater_diplomacy(state->position, defs, state->battle, 2, &state->strategy_random, nullptr);
        expect(pending == no_pledge, "Invalid pledges must not consume the donor's new decision or change its RNG");

        review(away);
        const auto& received = away.position.countries.at(3).resources;
        expect(received.money == hai.resources.money + 25 && received.industry == hai.resources.industry + 8 &&
                   away.position.countries.at(2).resources.money == gbr.resources.money - 25 &&
                   away.position.countries.at(2).resources.industry == gbr.resources.industry - 8,
               "A surviving landless ally must receive the full scheduled transfer");
        const auto paid_once = away;
        review(away);
        expect(away == paid_once, "Revisiting a living recipient must not double-pay or duplicate merit");
    }

    // Round 3 recurring payment must preserve aid_until_round == 4 and conserve totals.
    s.battle.round = 3;
    evaluate_theater_diplomacy(s.position, defs, s.battle, 2, &s.strategy_random, nullptr);
    expect(s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money == total_m_before,
           "Recurring round 3 subsidy must conserve money");
    expect(s.position.diplomacy.at(key).aid_until_round == 4,
           "Recurring round 3 payment must not truncate aid_until_round");

    // Round 5 clears expired commitment.
    s.battle.round = 5;
    evaluate_theater_diplomacy(s.position, defs, s.battle, 2, &s.strategy_random, nullptr);
    expect(s.position.diplomacy.at(key).aid_until_round == 0 && s.position.diplomacy.at(key).aid_donor == -1,
           "Completed subsidy should clear after aid_until_round");

    // Near-9999 cap check: aid must clamp to 9999 headroom so recipient's next turn never overflows sector claims.
    s.position.countries.at(3).resources = {9990, 9995, 100};
    s.position.countries.at(3).sector_budgets.clear();
    s.position.countries.at(3).sector_budgets[2] = {7500, 7500, 0};
    const int cap_total_m = s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money;
    const int cap_total_i = s.position.countries.at(2).resources.industry + s.position.countries.at(3).resources.industry;
    expect(grant_diplomatic_aid(s.position, 2, 3, {25, 8, 0}, 5, 1, "capped_subsidy"),
           "Subsidy near 9999 cap with positive headroom must clamp and succeed");
    expect(s.position.countries.at(3).resources.money == 9999 &&
               s.position.countries.at(3).resources.industry == 9999,
           "Recipient resources must clamp at 9999");
    expect(s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money == cap_total_m &&
               s.position.countries.at(2).resources.industry + s.position.countries.at(3).resources.industry == cap_total_i,
           "Clamped subsidy must strictly conserve donor + recipient totals");
    validate_game_state(s, defs);
    expect(!grant_diplomatic_aid(s.position, 2, 3, {25, 8, 0}, 5, 1, "at_cap_subsidy"),
           "Subsidy to a recipient already at 9999/9999 must return false cleanly");
}

void test_commander_changes_applied_orders() {
    auto defs = make_defs();
    defs.construction_avoid[0] = {3, 6, 9, 12, 15, 18, 20};
    struct Position {
        int center_level, east_level, cavalry, east_guard, reserve, enemy_center, enemy_east;
    };
    const auto position = [&](Position p) {
        auto s = make_diplomacy_state();
        add_city(s, 0, 26, 2, 0, 1);
        add_city(s, 0, 35, p.center_level, 1);
        add_city(s, 0, 44, p.east_level, 2);
        add_city(s, 1, 38, 2, -1, 1);
        add_city(s, 1, 47, 2, -1, 1);
        add_unit(s, 0, 34, 1, p.cavalry, 1);
        add_unit(s, 0, 43, 0, p.east_guard, 2);
        add_unit(s, 0, 33, 1, p.reserve, 1);
        add_unit(s, 1, 37, 0, p.enemy_center, 1);
        add_unit(s, 1, 46, 0, p.enemy_east, 2);
        s.position.tiles[34].unit->commander = CommanderSnapshot{
            101, {2,2,2,2,2,2,2}, 2, {-1,-1}, 2, 1, false, 0, 0, 0, CommanderTraits{0,0,0,0,"baseline"}};
        s.strategy_random.seed(1805);
        initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
        return s;
    };
    const auto first_march = [&](runtime::GameState state, const auto& directives, int source) {
        const auto identity = state.position.tiles.at(source).unit.value().identity;
        state.position.countries.at(0).theater_directives = directives;
        state.position.delegated_turn = true;
        for (int step = 0; step < 8 && state.turn.current_country == 0; ++step) {
            auto tick = advance_ai_tick(state.position, defs, state.battle, state.turn, state.headquarters,
                                        state.ai, state.bounds, state.battle_random, state.platform_random,
                                        true, AiPolicy::enhanced, &state.strategy_random);
            if (!tick.action) continue;
            const auto& command = tick.action->command;
            if (command.kind != AiCommandKind::move || command.source != source || command.target == source)
                continue;
            const auto& arrived = state.position.tiles.at(command.target).unit;
            expect(arrived && arrived->identity == identity, "Assigned formation must reach the ordered square");
            return command.target;
        }
        throw std::runtime_error("The delegated sector did not march the assigned formation");
    };
    const auto compare_assignment = [&](Position p, auto change, int source, int first, int alternative,
                                        const char* message) {
        const auto starting = position(p);
        auto before = starting;
        auto after = before;
        change(*after.position.tiles[34].unit->commander);
        (void)apply_theater_joint_plan(before.position, defs, before.battle, 0);
        (void)apply_theater_joint_plan(after.position, defs, after.battle, 0);
        const auto& baseline = before.position.countries.at(0).theater_directives;
        const auto& changed = after.position.countries.at(0).theater_directives;
        expect(!baseline.empty() && !changed.empty() && baseline != changed, message);
        // Only pass the resulting orders downstream. Both tactical boards retain the same commander.
        expect(first_march(starting, baseline, source) == first &&
               first_march(starting, changed, source) == alternative, message);
    };
    compare_assignment({2,1,140,180,180,420,220}, [](auto& c){ c.traits->risk_appetite = 2; },
                       43, 44, 39, "Changing risk alone must alter applied deployment");
    compare_assignment({2,2,130,180,150,400,220}, [](auto& c){ c.abilities[2] = 5; },
                       43, 44, 39, "Changing artillery command alone must alter applied deployment");
    compare_assignment({2,1,120,140,120,300,160}, [](auto& c){ c.rank_experience = 2750; },
                       33, 62, 35, "Changing experience alone must alter applied deployment");

    auto peers = position({2,3,145,220,145,303,99});
    auto& second = peers.position.tiles[33].unit;
    second->commander = peers.position.tiles[34].unit->commander;
    second->commander->definition_id = 102;
    auto titled = peers;
    auto decorated = peers;
    titled.position.tiles[33].unit->commander->nobility_rank++;
    const auto fact = MeritEntry{1, 0, 102, second->identity, MeritEventKind::major_victory, 33, 12, "battle:previous"};
    expect(record_war_merit(decorated.position, fact), "Record personal merit for second officer");
    const auto appointed = [&](auto& s) {
        (void)apply_theater_joint_plan(s.position, defs, s.battle, 0);
        return s.position.countries.at(0).theater_directives.at(1).lead_commander_id;
    };
    expect(appointed(peers) == 101 && appointed(titled) == 102 && appointed(decorated) == 102,
           "Title and personal merit must independently change the officer appointed to an actual directive");
}

void test_commander_synergy_attribution() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 0, 11 + 1 * 24, 2);
    add_city(s, 0, 20 + 1 * 24, 2);
    add_city(s, 1, 14 + 1 * 24, 2, -1, 1);
    add_city(s, 1, 23 + 1 * 24, 2, -1, 1);
    add_city(s, 2, 16 + 1 * 24, 1);
    add_city(s, 3, 17 + 1 * 24, 1);

    // Sector 1: aggressive noble cavalry commander; Sector 2: cautious fortress specialist.
    const int sec1_tile = 10 + 1 * 24;
    const int sec2_tile = 19 + 1 * 24;
    add_unit(s, 0, sec1_tile, 1, 160, 1);
    add_unit(s, 0, sec2_tile, 0, 160, 2);
    s.position.tiles[sec1_tile].unit->commander = CommanderSnapshot{
        101, {3, 5, 4, 0, 1, 4, 2}, 2, {-1, -1}, 6, 5, false, 0, 500, 300, std::nullopt};
    s.position.tiles[sec2_tile].unit->commander = CommanderSnapshot{
        102, {2, 1, 1, 0, 5, 1, 2}, 2, {-1, -1}, 4, 2, false, 0, 300, 100, std::nullopt};
    add_unit(s, 1, 14 + 1 * 24, 0, 120, 1);
    add_unit(s, 1, 23 + 1 * 24, 0, 120, 2);

    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);

    const auto syn1 = evaluate_sector_commander_synergy(s.position, defs, 0, 1);
    const auto syn2 = evaluate_sector_commander_synergy(s.position, defs, 0, 2);
    expect(syn1.lead_commander_id == 101 && syn2.lead_commander_id == 102, "Unexpected sector lead commanders");
    expect(syn1.traits.style_tag == "锐进集中" && syn2.traits.style_tag == "稳守筑垒",
           "Realistic 0-5 commander abilities must map to expected style tags");
    expect(syn1.traits.risk_appetite > syn2.traits.risk_appetite,
           "Cavalry assault commander must have higher risk_appetite than fort defender");
    expect(syn1.nobility_weight > syn2.nobility_weight, "Non-merged nobility weights must stay distinct");
    expect(syn1.command_alignment != syn2.command_alignment, "Command specialization must remain separate");

    const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    const auto* picked = trace.chosen();
    expect(picked != nullptr && picked->feasible, "Expected feasible joint candidate with commander synergy");
    expect(!picked->doctrine_tag.empty(), "Chosen candidate must carry doctrine_tag");
    expect(picked->commander_attribution.find("c101") != std::string::npos ||
               picked->commander_attribution.find("c102") != std::string::npos,
           "Chosen candidate must retain attributable commander influence string");
}

void test_reserves_report_actual_departures() {
    auto s = make_diplomacy_state();
    const auto defs = make_defs();
    add_city(s, 0, 26, 2);
    add_city(s, 1, 38, 3);
    const auto first = add_unit(s, 1, 34, 0, 160, 1);
    const auto second = add_unit(s, 1, 35, 0, 160, 1);
    initialize_theater_hegemony(s.position, s.battle, true, 2);
    auto& nation = s.position.countries.at(1);
    nation.theater_directives[1] = {1, FrontMission::defend, 38, 80, {}, 1, 1, {first, second}};
    auto status = [&](std::uint64_t identity, int tile) {
        return std::string(theater_reserve_status(s.position.countries.at(1).theater_directives.at(1), identity, tile));
    };
    auto march = [&](int from, int to) {
        return execute_movement(s.position, defs, 1, from, to, s.battle, s.battle_random, s.platform_random, true);
    };
    expect(status(first, 34) == "committed" && status(second, 35) == "committed", "Assignments alone cannot report movement");
    expect(march(34, 36).status == MovementStatus::applied && status(first, 36) == "in_transit" &&
           status(second, 35) == "committed", "Each reserve must have its own actual departure");
    s = decode_game_save(encode_game_save(s, 1, defs), s.content_id, defs).state;
    expect(status(first, 36) == "in_transit" && status(second, 35) == "committed", "Restore must preserve separate reserve states");
    expect(march(35, 38).status == MovementStatus::applied && status(second, 38) == "arrived" &&
           status(first, 36) == "in_transit", "Only the formation physically at the objective can report arrival");
}

void test_endgame_alliance_incentives() {
    const auto defs = make_defs();
    auto base = make_diplomacy_state();
    base.position.countries.at(1).relationship_group = 1;
    add_city(base, 0, 26, 3, 0, 1);
    add_city(base, 1, 28, 2, 1, 1);
    add_unit(base, 0, 26, 0, 160, 0);
    add_unit(base, 1, 28, 0, 130, 0);
    initialize_theater_diplomacy(base.position, defs, base.battle, base.strategy_random);
    initialize_theater_hegemony(base.position, base.battle, true, 2);

    const auto withdrawals = [&](int trust, bool common_enemy) {
        auto setup = base;
        if (common_enemy) {
            add_city(setup, 2, 46, 3, 2, 1);
            for (int ally : {0, 1}) {
                apply_diplomatic_change(setup.position, defs, nullptr, ally, 2, DiplomaticStatus::war, 1, "shared_enemy");
            }
        }
        setup.position.diplomacy.at(make_diplomatic_key(0, 1)).trust = trust;
        int count = 0;
        for (int seed = 0; seed < 128; ++seed) {
            auto s = setup;
            s.strategy_random.seed(seed);
            for (s.battle.round = 3; s.battle.round <= 8; ++s.battle.round) {
                evaluate_theater_diplomacy(s.position, defs, s.battle, 0, &s.strategy_random, &s.ai);
                if (diplomatic_status(s.position, 0, 1) != DiplomaticStatus::allied) {
                    ++count;
                    break;
                }
            }
        }
        return count;
    };
    const int low_trust = withdrawals(0, false);
    const int high_trust = withdrawals(80, false);
    expect(high_trust > 0 && high_trust < low_trust && low_trust < 128,
           "Trust must influence the government's choice while retention and withdrawal remain possible");
    expect(withdrawals(0, true) == 0, "An active shared enemy must prevent peaceful-endgame pact withdrawal");
}

void test_guest_survives_loss_of_last_tile() {
    auto defs = make_defs();
    defs.army_sets["aus"][{0, 0}] = {0};
    defs.construction_recruits[0] = {{{0, 0}}, {{0, 0}}, {{0, 0}}};
    defs.construction_avoid[0] = {0, 0, 0};
    defs.installation_penalties[0] = {0, 0, 0};
    defs.cards[46] = {CardKind::special, 0, 0, 90, 10, 0};
    auto base = make_diplomacy_state();
    base.turn.current_country = 2;
    add_city(base, 0, 26, 3);
    add_city(base, 1, 35, 2);
    add_city(base, 2, 44, 2);
    const auto guest = add_unit(base, 0, 27, 0, 140, 0);
    set_guest_country(base.position, 27, 3);
    base.position.tiles.at(27).unit->movement = 0;
    base.position.tiles.at(27).unit->attack_blocked = true;
    add_unit(base, 1, 28, 0, 40, 0);
    initialize_theater_diplomacy(base.position, defs, base.battle, base.strategy_random);
    apply_diplomatic_change(base.position, defs, nullptr, 0, 3, DiplomaticStatus::allied, 1, "allied_host");
    apply_diplomatic_change(base.position, defs, nullptr, 1, 3, DiplomaticStatus::war, 1, "outside_war");
    const auto restore = [&](const runtime::GameState& s) {
        return decode_game_save(encode_game_save(s, 1, defs), s.content_id, defs).state;
    };
    for (int survival : {1, 2}) {
        auto s = base;
        s.position.countries.at(3).survival_mode = survival;
        expect(!country_is_defeated(s.position, 3), "The visiting formation sustains its own country");
        const auto before = s;
        expect(!runtime::pending_country_elimination(s) && !runtime::present_country_elimination(s) && s == before,
               "Notification skipped a surviving guest nation");
        expect(!report_next_elimination(s.position, s.battle, true) && s == before,
               "Instant updates must use the same survival test");
        auto legacy = s;
        legacy.position.countries.at(3).elimination_reported = true;
        expect(restore(legacy) == s, "A previously acknowledged false notification must not suppress a restored turn");
        legacy.turn.prompt = TurnPrompt::country_eliminated;
        legacy.turn.eliminated_country = 3;
        expect(restore(legacy) == s, "A pending false notification must not survive a cold start");
        runtime::CareerState career{};
        career.content_id = s.content_id;
        career.profile_content_id = "guest-survival-test";
        career.battle_slot = "guest";
        career.battle = legacy;
        const auto bytes = encode_career_save(career, 2, defs);
        const auto resumed = decode_career_save(bytes, career.content_id, career.profile_content_id, defs);
        career.battle = s;
        expect(resumed.state == career, "Embedded saves must repair the same stale elimination flag");
        advance_battle_turn(s.position, defs, s.battle, s.turn, s.battle_random, &s.strategy_random);
        expect(s.turn.current_country == 3 && s.position.tiles[27].unit->movement > 0 &&
               commands_unit(s.position, 3, 27) && !commands_unit(s.position, 0, 27),
               "Only the visiting nation can receive the turn and command the unit");
        auto fast = restore(s);
        const auto action = runtime::advance_computer_play(s, defs, AiPolicy::enhanced);
        expect(action.status == AiTickStatus::submitted && s.ai.submitted && s.ai.submitted->country == 3 &&
               s.ai.submitted->source == 27 && s.position.tiles[27].unit->identity == guest,
               "A landless seat must reach a real first command");
        s = restore(s);
        const auto result = runtime::advance_computer_play(s, defs, AiPolicy::enhanced);
        expect(result.action && result.action->command.country == 3 && s.position.tiles[27].country == 0,
               "The guest action must settle without annexing the host");
        expect(runtime::advance_computer_batch(fast, defs, AiPolicy::enhanced, 2) == 2 && fast == s,
               "Fast and cold queued paths must agree including random streams");
    }
    for (bool building_only : {false, true}) {
        auto ended = base;
        if (building_only) ended.position.countries.at(3).survival_mode = 0;
        else {
            ended.position.tiles[27].unit.reset();
            set_guest_country(ended.position, 27, std::nullopt);
        }
        expect(country_is_defeated(ended.position, 3) && runtime::pending_country_elimination(ended) == 3 &&
               runtime::present_country_elimination(ended) && ended.turn.eliminated_country == 3 &&
               restore(ended) == ended, "A real defeat must still be delivered once and survive reload");
        acknowledge_turn_prompt(ended.position, defs, ended.battle, ended.turn, ended.battle_random);
        expect(!runtime::pending_country_elimination(ended), "Duplicate defeat notice");
    }
}

void test_delegated_coastal_march() {
    auto defs = make_defs();
    defs.terrain_type_by_id[1] = 1;
    defs.terrain_penalties[1] = {};
    defs.terrain_movement[1] = 1;
    defs.construction_recruits[0].resize(4);
    defs.construction_maximum_level[0] = 4;
    defs.construction_avoid[0] = {3, 6, 9, 12};
    defs.installation_penalties[0] = {0, 0, 0};
    for (int i = 37; i < 46; ++i)
        defs.cards[i] = {CardKind::special, -1, 0, 9999, 9999, 0};
    defs.cards[17] = {CardKind::recruit, 6, 0, 9999, 9999, 0};
    defs.cards[46] = {CardKind::special, -1, 0, 40, 10, 0};
    auto g = make_diplomacy_state();
    auto& board = g.position;
    board.countries.erase(3); // No empty nation to interrupt batch execution with an elimination prompt.
    board.delegated_turn = true;
    auto& country = board.countries.at(0);
    country.card_cooldowns.fill(-1);
    country.resources = {80, 40, 500};
    country.sector_budgets[1] = {80, 40, 0};
    add_city(g, 0, 26, 2, 0);
    add_city(g, 1, 46, 2, 1);
    add_city(g, 2, 47, 2, 2);
    for (int i = 0; i < 24; ++i) board.tiles[i].terrain_id = 1;
    for (int i = 24; i < 44; ++i) change_territory_owner(board, i, 0);
    const auto mover = add_unit(g, 0, 33, 0, 160, 1);
    board.tiles[33].unit->behavior = 1;
    g.strategy_random.seed(1805);
    initialize_theater_diplomacy(board, defs, g.battle, g.strategy_random);
    initialize_theater_hegemony(board, g.battle, true, 2);
    country.front.reviewed_round = g.battle.round;
    const auto resume = [&](const runtime::GameState& state) {
        auto restored = decode_game_save(encode_game_save(state, 1, defs), state.content_id, defs).state;
        expect(restored == state, "Coastal march changed across save and resume");
        return restored;
    };
    const auto step = [&](runtime::GameState& state) {
        return runtime::advance_computer_play(state, defs, AiPolicy::enhanced);
    };
    auto poor = g;
    poor.position.countries.at(0).resources.money = 0;
    poor.position.countries.at(0).sector_budgets[1].money = 0;
    const auto plain = step(poor);
    expect(plain.plan && plain.plan->source == 33 && plain.plan->intermediate == 37 &&
               !poor.ai.followup, "Unfunded coastal march needs no card");

    auto underfunded = g;
    auto& treasury = underfunded.position.countries.at(0);
    treasury.sector_budgets[1].money = 39;
    treasury.sector_budgets[0].money = 41;
    const auto move_only = step(underfunded);
    expect(move_only.plan && move_only.plan->kind == AiPlanKind::move_or_wait &&
               move_only.plan->source == 33 && move_only.plan->intermediate == 37 &&
               underfunded.ai.submitted && !underfunded.ai.followup,
           "Delegated movement committed a transport card using the player's money");
    underfunded = resume(underfunded);
    const auto settled = step(underfunded);
    expect(settled.action && std::get<MovementResult>(settled.action->action).status == MovementStatus::applied &&
               !underfunded.ai.followup && underfunded.position.tiles[37].unit->identity == mover &&
               !underfunded.position.tiles[37].unit->transported &&
               underfunded.position.countries.at(0).resources == country.resources &&
               underfunded.position.countries.at(0).sector_budgets.at(0).money == 41,
           "Ordinary movement charged another sector for transport");

    auto queued = g;
    const auto proposed = step(queued);
    expect(proposed.plan && proposed.plan->kind == AiPlanKind::move_card && queued.ai.submitted &&
               queued.ai.submitted->kind == AiCommandKind::move && queued.ai.submitted->target == 37 &&
               queued.ai.followup && queued.ai.followup->card == 46 && queued.ai.followup->expected_unit == mover,
           "Transport eligibility erased or detached a delegated march");
    queued = resume(queued);
    const auto march = step(queued);
    expect(march.action && std::get<MovementResult>(march.action->action).status == MovementStatus::applied &&
               queued.position.tiles[37].unit && queued.position.tiles[37].unit->identity == mover &&
               queued.position.countries.at(0).resources == country.resources, "Charged before transport settlement");
    queued = resume(queued);
    // Switching policy after a save must not turn a bound theater order
    // into a classic unbound card submission.
    for (const auto policy : {AiPolicy::enhanced, AiPolicy::classic}) {
        for (bool replace : {false, true}) {
            auto stale = queued;
            auto& b = stale.position;
            if (replace) b.tiles[37].unit->identity = allocate_unit_identity(b);
            else b.countries.at(0).sector_budgets[1].money = 0;
            const auto next = runtime::advance_computer_play(stale, defs, policy);
            expect(!stale.ai.followup && (!stale.ai.submitted || stale.ai.submitted->card != 46 || next.plan) &&
                       b.countries.at(0).resources == country.resources, "Stale transport order survived revalidation");
        }
    }
    step(queued);
    expect(queued.ai.submitted && queued.ai.submitted->kind == AiCommandKind::card &&
               queued.ai.submitted->card == 46 && !queued.ai.followup &&
               queued.position.countries.at(0).resources == country.resources, "Missing queued transport purchase");
    queued = resume(queued);
    const auto purchase = step(queued);
    const auto& paid = queued.position.countries.at(0);
    expect(purchase.action && std::get<CardPurchaseResult>(purchase.action->action).purchased &&
               queued.position.tiles[37].unit->transported && paid.resources.money == 40 &&
               paid.resources.industry == 30 && paid.sector_budgets.at(1).money == 40 &&
               paid.sector_budgets.at(1).industry == 30, "Transport must debit the acting sector exactly once");
    auto fast = g;
    expect(runtime::advance_computer_batch(fast, defs, AiPolicy::enhanced, 4) == 4 && fast == queued,
           "Batched transport differed from queued settlement");
    auto instant = g;
    for (int i = 0; i < 2; ++i) {
        const auto tick = advance_ai_tick(instant.position, defs, instant.battle, instant.turn, instant.headquarters,
                                          instant.ai, instant.bounds, instant.battle_random, instant.platform_random,
                                          true, AiPolicy::enhanced, &instant.strategy_random);
        expect(tick.action && (i == 0 ? instant.ai.followup && instant.ai.followup->expected_unit == mover
                                      : !instant.ai.followup), "Instant transport lost its formation");
    }
    expect(instant.position.tiles == queued.position.tiles && instant.position.countries.at(0).resources == paid.resources &&
               instant.battle_random.state() == queued.battle_random.state() &&
               instant.strategy_random.state() == queued.strategy_random.state() &&
               instant.platform_random.state() == queued.platform_random.state(),
           "Instant transport differed from queued settlement");
    auto protected_unit = g;
    protected_unit.position.tiles[33].unit->command_sector = 0;
    step(protected_unit);
    expect(!protected_unit.ai.followup && (!protected_unit.ai.submitted || protected_unit.ai.submitted->source != 33),
           "A delegated march took a player formation");
}

void test_guest_station_recovery() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    auto& b = s.position;
    b.dynamic_battlefield = true;
    b.countries.at(0).ai_controlled = true;
    for (int i = 0; i < b.grid.tile_count(); ++i)
        if (i != 28) change_territory_owner(b, i, 0);
    add_city(s, 0, 26, 1);
    add_city(s, 1, 28, 3);
    const auto uid = add_unit(s, 0, 26, 0, 160, 0);
    b.tiles[26].unit->strength = 40;
    const auto key = make_diplomatic_key(0, 1);
    b.diplomacy[key].status = DiplomaticStatus::military_access;
    const CandidateDecision scope(0, true);
    const auto move = [&](runtime::GameState& game, int from, int to) {
        return execute_movement(game.position, defs, 0, from, to, game.battle,
                                game.battle_random, game.platform_random).status == MovementStatus::applied;
    };
    expect(move(s, 26, 28) && b.tiles[28].guest_country == 0, "Could not post wounded guest");
    begin_unit_turn(*b.tiles[28].unit, defs, b.countries.at(0), 2);

    // With no enemy formations or directive, the only better shelter after losing access
    // is the weaker home facility. Test the engagement fallback against actual end-of-turn HP.
    const auto compare = [&](DiplomaticStatus status, bool disrupted, int expected) {
        auto hold = s;
        auto& p = hold.position;
        p.diplomacy.at(key).status = status;
        p.tiles[28].industry_disrupted = disrupted;
        const auto request = first_ai_unit(p, 0);
        expect(request && request->source == 28 && commands_unit(p, 0, 28) && !commands_unit(p, 1, 28),
               "Diplomacy changed command authority");
        const auto plan = plan_ai_engagement(p, defs, 0, s.bounds, *request);
        auto leave = hold;
        expect(move(leave, 28, 26), "Return to home station denied");
        finish_tile_turn(leave.position, defs, 26, leave.battle_random, 0);
        finish_tile_turn(p, defs, 28, hold.battle_random, 0);
        const auto& post = p.tiles[28];
        expect(post.unit && post.unit->identity == uid && post.country == 1 && post.guest_country == 0 &&
               post.unit->strength == expected && leave.position.tiles[26].unit->strength == 50,
               "Unexpected recovery or ownership change");
        expect(plan && plan->kind == AiPlanKind::move_or_wait && plan->source == 28 &&
               plan->intermediate == (expected > 50 ? 28 : 26), "Planner credited unusable station supply");
    };
    compare(DiplomaticStatus::allied, false, 60);
    compare(DiplomaticStatus::military_access, false, 60);
    compare(DiplomaticStatus::military_access, true, 40);
    compare(DiplomaticStatus::neutral, false, 40);
    compare(DiplomaticStatus::war, false, 40);
}

void test_host_recovery_after_guest_departure() {
    auto defs = make_defs();
    defs.construction_recruits[0] = {{{0, 0}}, {{0, 0}}, {{0, 0}}, {{0, 0}}};
    defs.construction_maximum_level[0] = 4;
    for (int card = 37; card <= 46; ++card)
        defs.cards[card] = {CardKind::special, -1, 0, 9999, 9999, 0};
    defs.cards[17] = {CardKind::recruit, 6, 0, 9999, 9999, 0};
    auto s = make_diplomacy_state();
    auto& p = s.position;
    auto& host = p.countries.at(1);
    host.relationship_group = 1;
    host.army_technology[0] = 0;
    host.army_technology[6] = -1;
    host.card_cooldowns.fill(-1);
    host.reforms.fill(maximum_reform_level);
    host.sector_budgets[0] = {300, 100, 0};
    host.survival_mode = 0;
    add_city(s, 0, 26, 3, 0, 1);
    add_city(s, 1, 28, 2, 1, 1);
    add_city(s, 2, 34, 2, 2, 1);
    change_territory_owner(p, 27, 1);
    change_territory_owner(p, 29, 0);
    const auto visitor = add_unit(s, 0, 26, 0, 160, 0);
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(p, defs, s.battle, s.strategy_random);
    initialize_theater_hegemony(p, s.battle, true, 2);
    const auto move = [&](auto& game, int seat, int from, int to) {
        return execute_movement(game.position, defs, seat, from, to, game.battle,
                                game.battle_random, game.platform_random, false).status == MovementStatus::applied;
    };
    expect(move(s, 0, 26, 28), "Could not station the visiting regiment");
    begin_country_turn(p, defs, 0, 2);
    s.battle.round = 2;
    const auto parked = decode_game_save(encode_game_save(s, 1, defs), s.content_id, defs).state;
    expect(!commands_unit(p, 1, 28) && !can_play_card(p, defs, 1, 0, 28) &&
           !recover_field_army(p, defs, s.battle, 1, s.bounds), "Host commandeered or displaced a guest");
    // One legal counterfactual. Never prescribe when the guest must depart.
    auto vacant = parked;
    expect(move(vacant, 0, 28, 29), "The sending country lost control of its visitor");
    for (bool delegated : {false, true}) {
        auto game = vacant;
        auto& board = game.position;
        board.countries.at(0).ai_controlled = delegated;
        board.countries.at(1).ai_controlled = !delegated;
        board.delegated_turn = delegated;
        board.player_sector = delegated ? 1 : 0;
        board.countries.at(1).front.reviewed_round = game.battle.round;
        game.turn.current_country = 1;
        const auto before = board.countries.at(1).resources;
        const auto quote = card_cost(defs, 0, &board.tiles[28]);
        const auto tick = advance_ai_tick(board, defs, game.battle, game.turn, game.headquarters, game.ai,
            game.bounds, game.battle_random, game.platform_random, false, AiPolicy::enhanced);
        expect(tick.status == AiTickStatus::submitted && game.ai.submitted &&
               game.ai.submitted->kind == AiCommandKind::card && game.ai.submitted->target == 28 &&
               game.ai.submitted->card == 0 && board.countries.at(1).resources == before,
               "The only legal recovery purchase must queue without paying early");
        const auto result = settle_ai_command(board, defs, game.battle, game.turn, game.headquarters, game.ai,
            game.battle_random, game.platform_random, AiPolicy::enhanced);
        const auto& nation = board.countries.at(1);
        expect(std::get<CardPurchaseResult>(result.action).recruited && commands_unit(board, 1, 28) &&
               board.tiles[29].unit && board.tiles[29].unit->identity == visitor &&
               nation.resources == balance_after_card(before, 0, quote) &&
               nation.sector_budgets.at(0).money == 300 - quote.money &&
               nation.sector_budgets.at(0).industry == 100 - quote.industry,
               "Guest departure must free the host site and charge its budget exactly once");
    }
    auto exposed = parked;
    change_territory_owner(exposed.position, 52, 2);
    add_unit(exposed, 2, 52, 0, 160, 0);
    const auto sight = compute_theater_visibility(exposed.position, defs, 0);
    const CandidateDecision scope(0, true);
    expect(city_entry_threatened(exposed.position, defs, 28, sight) &&
           reserve_ai_garrison(exposed.position, defs, 28, true, sight),
           "The guest must recognize an adjacent capture threat");
    expect(move(exposed, 0, 28, 29) && move(exposed, 2, 52, 28) && exposed.position.tiles[28].country == 2 &&
           !can_play_card(exposed.position, defs, 1, 0, 28), "An earlier enemy entry closes the recruitment window");
}

void test_stationing_and_unification() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    s.position.countries.at(1).relationship_group = 1;
    add_city(s, 0, 26, 3, 0, 1);
    add_city(s, 1, 28, 2, 1, 1);
    change_territory_owner(s.position, 27, 1);
    change_territory_owner(s.position, 29, 0);
    const auto unit = add_unit(s, 0, 26, 0, 160, 0);
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    initialize_theater_hegemony(s.position, s.battle, true, 2);
    const auto allied_income = country_income(s.position, defs, 1);
    const int upkeep = country_food_consumption(s.position, defs, 0);
    auto move = [&](int from, int to) {
        return execute_movement(s.position, defs, 0, from, to, s.battle, s.battle_random, s.platform_random, false);
    };
    const auto station = move(26, 28);
    expect(station.status == MovementStatus::applied && station.undo.has_value(), "Guest march must succeed");
    expect(s.position.tiles[27].country == 1 && s.position.tiles[28].country == 1 &&
               !s.position.tiles[28].industry_disrupted && s.position.tiles[28].unit->identity == unit &&
               commands_unit(s.position, 0, 28) && !commands_unit(s.position, 1, 28),
           "Passage cannot annex the corridor, disrupt the host city, or transfer the guest army");
    expect(country_income(s.position, defs, 1) == allied_income &&
               country_food_consumption(s.position, defs, 0) == upkeep && country_food_consumption(s.position, defs, 1) == 0,
           "Host must keep the city's income and guest nation must pay for its own army");
    expect(!refresh_battle_result(s.position, s.battle), "Stationing at the final allied capital must not win");
    const auto parked = decode_game_save(encode_game_save(s, 1, defs), s.content_id, defs).state;
    expect(parked == s && parked.position.guest_tiles.contains(28), "Cold restore must retain guest ownership");
    auto contested = parked;
    add_unit(contested, 2, 52, 0, 120, 0);
    apply_diplomatic_change(contested.position, defs, &contested.ai, 1, 2, DiplomaticStatus::allied, 2, "host_alliance");
    const auto from_guest = attack_targets(contested.position, defs, 28);
    const auto against_guest = attack_targets(contested.position, defs, 52);
    expect(std::find(from_guest.begin(), from_guest.end(), 52) != from_guest.end() &&
           std::find(against_guest.begin(), against_guest.end(), 28) != against_guest.end(),
           "Guest can fight its enemy even though the ground belongs to that enemy's ally");
    const auto roster = formation_tiles(contested.position, 0);
    expect(std::find(roster.begin(), roster.end(), 28) != roster.end() && formation_tiles(contested.position, 1).empty(),
           "Stationed formation must appear only on its own nation's roster");
    expect(undo_movement(s.position, defs, 0, *station.undo) && s.position.guest_tiles.empty() &&
               s.position.tiles[28].country == 1, "Undo must restore both nationalities");
    s = parked;
    begin_country_turn(s.position, defs, 1, 2);
    expect(s.position.tiles[28].unit->movement == 0, "Host turn cannot refresh visiting troops");
    begin_country_turn(s.position, defs, 0, 2);
    expect(move(28, 29).status == MovementStatus::applied && s.position.tiles[28].country == 1 &&
               s.position.guest_tiles.empty(), "Home command must be able to march on next turn");
    const auto before = s.position.countries.at(1).territory_order;
    int broke = 0, declared = 0;
    for (int round = 3; round <= 100 && !declared; ++round) {
        s.battle.round = round;
        evaluate_theater_diplomacy(s.position, defs, s.battle, 0, &s.strategy_random, &s.ai);
        const auto status = diplomatic_status(s.position, 0, 1);
        if (status == DiplomaticStatus::neutral && !broke) {
            broke = round;
            expect(move(29, 28).status != MovementStatus::applied, "Closed border cannot be crossed in peace");
        }
        if (status == DiplomaticStatus::war) declared = round;
        expect(before == s.position.countries.at(1).territory_order && !refresh_battle_result(s.position, s.battle),
               "Neither treaty withdrawal nor war declaration can transfer territory or grant victory");
    }
    expect(broke > 0 && declared > broke, "Unification must allow separate autonomous withdrawal and war");
    begin_country_turn(s.position, defs, 0, declared);
    const auto final_march = move(29, 28);
    expect(final_march.status == MovementStatus::applied && final_march.battle_ended && s.battle.player_won.value_or(false) &&
               s.position.countries.at(1).territory_order.empty(), "Only actual capture can finish the global campaign");
}

void test_merit_idempotent_honors_and_v21_save() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 1, 11 + 1 * 24, 2);
    add_city(s, 2, 18 + 1 * 24, 2);
    add_city(s, 3, 21 + 1 * 24, 1);
    s.strategy_random.seed(1815);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);

    // Anti-farming: unique fact_key accepted once, repeat rejected.
    expect(record_war_merit(s.position, {1, 0, 101, 10, MeritEventKind::objective_captured, 11 + 24, 22, "cap:0:35"}),
           "First unique capture merit must succeed");
    expect(!record_war_merit(s.position, {2, 0, 101, 10, MeritEventKind::objective_captured, 11 + 24, 22, "cap:0:35"}),
           "Repeat capture of identical objective fact_key must be rejected");
    expect(record_war_merit(s.position, {1, 0, 101, 10, MeritEventKind::city_relieved, 2 + 24, 15, "relief:0:26:r1"}),
           "Relief merit must succeed");
    expect(record_war_merit(s.position, {1, 3, -1, 0, MeritEventKind::objective_captured, 20 + 24, 32, "cap:3:44"}),
           "Haiti breakthrough merit must succeed");

    const auto fra_first = evaluate_national_honors(s.position, 0, 1);
    expect(fra_first.size() >= 2, "Expected both historical French order and original relief cross");
    expect(std::any_of(fra_first.begin(), fra_first.end(), [](const NationalHonorAward& h) {
               return h.award_id == "fra_legion_honneur" && h.provenance == HonorProvenance::historical;
           }),
           "France must receive historical Legion d'Honneur provenance");
    expect(std::any_of(fra_first.begin(), fra_first.end(), [](const NationalHonorAward& h) {
               return h.award_id == "orig_bastion_relief_cross" && h.provenance == HonorProvenance::game_original;
           }),
           "Relief cross must declare game_original provenance");

    // Re-evaluating with shifted secondary merit must stay idempotent for national thresholds.
    expect(record_war_merit(s.position, {2, 0, 102, 11, MeritEventKind::major_victory, 12 + 24, 16, "kill:0:u99"}),
           "Secondary commander merit must record");
    const auto fra_repeat = evaluate_national_honors(s.position, 0, 2);
    expect(fra_repeat.empty(), "Re-evaluating threshold honors must remain strictly idempotent");

    const auto hai_awards = evaluate_national_honors(s.position, 3, 1);
    expect(std::any_of(hai_awards.begin(), hai_awards.end(), [](const NationalHonorAward& h) {
               return h.provenance == HonorProvenance::game_original;
           }),
           "Countries without specific historical order dataset must receive game_original honors");

    const auto encoded = encode_game_save(s, 1, defs);
    const auto decoded = decode_game_save(encoded, s.content_id, defs);
    expect(decoded.format_version == current_game_format && current_game_format >= 21,
           "Expected save schema version >= 21");
    expect(decoded.state == s, "v21 save/load roundtrip must match completely");
    auto different_strategy = decoded.state;
    (void)different_strategy.strategy_random.next_u64();
    expect(different_strategy.battle_random.state() == s.battle_random.state() &&
               different_strategy.platform_random.state() == s.platform_random.state(),
           "A strategy draw must preserve the battle and platform random states");
    expect(different_strategy != s, "A strategy-only change must fail complete replay equality");
    const auto changed = encode_game_save(different_strategy, 1, defs);
    const auto restored = decode_game_save(changed, s.content_id, defs);
    expect(restored.state == different_strategy && restored.state != decoded.state,
           "The independent strategy state must survive a save and reload");

    // Negative validation checks: corrupted diplomacy key and duplicate merit fact_key.
    auto bad_key = s;
    bad_key.position.diplomacy.emplace(DiplomaticPairKey{2, 1}, DiplomaticRelation{});
    bool rejected = false;
    try {
        validate_game_state(bad_key, defs);
    } catch (const SaveError&) {
        rejected = true;
    }
    expect(rejected, "Save validator must reject non-canonical diplomacy key");

    auto bad_merit = s;
    bad_merit.position.merit_ledger.push_back(bad_merit.position.merit_ledger.front());
    rejected = false;
    try {
        validate_game_state(bad_merit, defs);
    } catch (const SaveError&) {
        rejected = true;
    }
    expect(rejected, "Save validator must reject duplicate merit fact_key");
}

void test_autonomous_ai_diplomacy_and_sovereignty() {
    const auto defs = make_defs();
    runtime::GameState s = make_diplomacy_state();
    // Add neutral Prussia-like actor (country 4, group 4) next to Austria (1) and France (0)
    CombatCountrySnapshot pru{4, true, 0.0f};
    pru.name = "pru";
    pru.army_country_name = "others";
    pru.resources = {320, 110, 500};
    s.position.countries.emplace(4, pru);

    add_city(s, 0, 2 + 1 * 24, 4, 1, 1);  // fra (human)
    add_city(s, 1, 12 + 1 * 24, 3, 2, 1); // aus
    add_city(s, 2, 20 + 1 * 24, 3, 3, 1); // gbr
    add_city(s, 3, 22 + 1 * 24, 1);       // hai
    add_city(s, 4, 8 + 1 * 24, 3, -1, 1); // pru adjacent to war zone
    add_unit(s, 4, 9 + 1 * 24, 1, 260, 1);
    add_unit(s, 0, 10 + 1 * 24, 0, 200, 1);
    add_unit(s, 1, 11 + 1 * 24, 0, 180, 1);

    s.strategy_random.seed(1806);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    expect(diplomatic_status(s.position, 1, 4) == DiplomaticStatus::neutral, "PRU must start neutral to AUS");

    // Simulate rounds 3..14 for PRU & AUS; verify autonomous alignment/war/truce events fire cleanly
    // and that AI never unilaterally declares exhaustion truce on non-AI human France.
    bool saw_alignment_or_war = false;
    for (int r = 3; r <= 14; ++r) {
        s.battle.round = r;
        evaluate_theater_diplomacy(s.position, defs, s.battle, 4, &s.strategy_random, &s.ai);
        if (diplomatic_status(s.position, 1, 4) != DiplomaticStatus::neutral ||
            diplomatic_status(s.position, 0, 4) == DiplomaticStatus::war) {
            saw_alignment_or_war = true;
            break;
        }
    }
    expect(saw_alignment_or_war, "Expected autonomous AI neutral alignment or war declaration across rounds 3..14");

    // Exhaustion truce test: AI AUS (1) overextended by 2 AI wars signs AI-vs-AI truce, never forces truce on human FRA (0).
    auto ex = make_diplomacy_state();
    add_city(ex, 0, 2 + 1 * 24, 4, 1, 1);  // fra (human!)
    add_city(ex, 1, 12 + 1 * 24, 3, 2, 1); // aus (AI)
    add_city(ex, 2, 22 + 1 * 24, 3, 3, 1); // distant AI foe
    ex.position.countries.at(2).relationship_group = 3; // Make country 2 a second AI enemy of AUS
    add_unit(ex, 0, 10 + 1 * 24, 0, 200, 1);            // threaten AUS city
    add_unit(ex, 2, 14 + 1 * 24, 0, 200, 1);            // threaten AUS city from 2nd AI foe
    add_city(ex, 1, 13 + 1 * 24, 2);                    // second threatened AUS city
    ex.strategy_random.seed(1805);
    initialize_theater_diplomacy(ex.position, defs, ex.battle, ex.strategy_random);
    // Disable subsidies cleanly so only status decisions are tested over several rounds.
    ex.position.countries.at(1).resources.money = 80;
    ex.position.countries.at(1).resources.industry = 20;
    ex.position.countries.at(1).theater_directives[2] = {2, FrontMission::advance, 22 + 1 * 24, 80, {}, 1, 1, {}};
    bool ai_truce_signed = false;
    for (int r = 5; r <= 20; ++r) {
        ex.battle.round = r;
        evaluate_theater_diplomacy(ex.position, defs, ex.battle, 1, &ex.strategy_random, &ex.ai);
        expect(diplomatic_status(ex.position, 0, 1) == DiplomaticStatus::war,
               "AI exhaustion truce must never unilaterally end war with human player");
        if (diplomatic_status(ex.position, 1, 2) == DiplomaticStatus::truce) {
            ai_truce_signed = true;
            expect(!ex.position.countries.at(1).theater_directives.contains(2),
                   "Autonomous exhaustion truce must atomically purge offensive directive against truce partner");
            break;
        }
    }
    expect(ai_truce_signed, "Expected overextended AI to negotiate AI-vs-AI exhaustion truce");

    // Verify expedition/reserve FrontOrder hygiene on war->truce transition + multilateral sanctioning trust penalty.
    auto san = make_diplomacy_state();
    add_city(san, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(san, 1, 11 + 1 * 24, 2, -1, 1);
    add_city(san, 2, 20 + 1 * 24, 2, -1, 1);
    add_unit(san, 0, 3 + 1 * 24, 0, 150, 1);
    add_unit(san, 0, 4 + 1 * 24, 1, 140, 1);
    add_unit(san, 1, 12 + 1 * 24, 0, 130, 1);
    add_unit(san, 2, 21 + 1 * 24, 0, 130, 2);
    san.strategy_random.seed(1805);
    initialize_theater_diplomacy(san.position, defs, san.battle, san.strategy_random);
    apply_diplomatic_change(san.position, defs, &san.ai, 0, 1, DiplomaticStatus::war, 2, "test_setup_war", 0);
    auto& f0 = san.position.countries.at(0).front;
    f0.mission = FrontMission::advance;
    f0.target = 11 + 1 * 24;
    f0.sector = 1;
    f0.issued_round = f0.reviewed_round = 2;
    f0.expedition_ship = san.position.tiles[3 + 1 * 24].unit->identity;
    f0.expedition_transport = san.position.tiles[4 + 1 * 24].unit->identity;
    apply_diplomatic_change(san.position, defs, &san.ai, 0, 1, DiplomaticStatus::truce, 3, "exhaustion_truce", 8);
    expect(f0.target == -1 && f0.expedition_ship == 0 && f0.expedition_transport == 0 && f0.reserve_unit == 0,
           "War->truce transition must atomically zero expedition_ship/expedition_transport/reserve_unit");
    san.battle.round = 3;
    persistence::validate_game_state(san, defs);

    // Multilateral sanctioning: country 1 and country 2 are allied; country 0 is neutral to both.
    apply_diplomatic_change(san.position, defs, &san.ai, 1, 2, DiplomaticStatus::allied, 4, "test_ally", 0);
    apply_diplomatic_change(san.position, defs, &san.ai, 0, 1, DiplomaticStatus::neutral, 4, "test_neutral", 0);
    apply_diplomatic_change(san.position, defs, &san.ai, 0, 2, DiplomaticStatus::neutral, 4, "test_neutral", 0);
    const int trust_before = san.position.diplomacy.at(make_diplomatic_key(0, 1)).trust;
    apply_diplomatic_change(san.position, defs, &san.ai, 0, 2, DiplomaticStatus::war, 5, "autonomous_war_declaration", 0);
    const int trust_after = san.position.diplomacy.at(make_diplomatic_key(0, 1)).trust;
    expect(trust_after <= trust_before - 16,
           "Opportunistic autonomous war declaration against 2 must trigger multilateral sanctioning trust drop from ally 1");
}

void test_emergent_narrative_v26_merit_promotions_and_lineage() {
    auto defs = make_defs();
    defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    defs.commanders[201] = CommanderDefinition{{1, 8, 0, 0}};
    defs.commanders[202] = CommanderDefinition{{3, 32, 0, 0}};
    auto s = make_diplomacy_state();
    s.position.player_sector = 1;
    add_city(s, 0, 2 + 1 * 24, 3, 0, 1);  // tile 26 (sector 0)
    add_city(s, 0, 9 + 1 * 24, 2, -1, 0); // tile 33 (sector 1, friendly supplied fallback city)
    add_city(s, 1, 12 + 1 * 24, 2, 1, 1); // tile 36 (sector 1, hostile objective city)
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    apply_diplomatic_change(s.position, defs, &s.ai, 0, 1, DiplomaticStatus::war, 1, "test_war", 0);

    // 1. battles_fought increments on attacker & defender in city_industry, and non-HQ campaign merit promotion works.
    const auto u_att = add_unit(s, 0, 10 + 1 * 24, 0, 140, 1); // tile 34
    const auto u_def = add_unit(s, 1, 11 + 1 * 24, 0, 15, 1);  // tile 35
    s.position.tiles[34].unit->commander = CommanderSnapshot{
        201, {3, 2, 2, 1, 2, 3, 1}, 2, {-1, -1}, 2, 1, false, 0, 0, 0, std::nullopt};
    s.position.tiles[35].unit->commander = CommanderSnapshot{
        202, {2, 2, 2, 1, 2, 2, 1}, 1, {-1, -1}, 2, 1, false, 0, 0, 0, std::nullopt};
    const int init_rank = s.position.tiles[34].unit->commander->rank;
    const int init_noble = s.position.tiles[34].unit->commander->nobility_rank;

    const auto atk = execute_attack(s.position, defs, {0, 34, 35, true, false},
                                    s.battle, s.headquarters, s.battle_random, s.platform_random);
    expect(atk.status == AttackStatus::applied, "Narrative v26 attack must succeed");
    expect(s.position.tiles[34].unit && s.position.tiles[34].unit->battles_fought == 1,
           "Attacker battles_fought must increment in city_industry");
    expect(!s.position.merit_ledger.empty(), "Killing commanded enemy must record major_victory merit");
    expect(s.position.merit_ledger.front().opponent_country == 1 &&
               s.position.merit_ledger.front().sector == 1,
           "Attack merit must record sector and opponent_country");

    // 2. Capture hostile city -> cities_captured++, objective_captured links causal_parent_index,
    //    total commander merit >= 20 -> idempotent +1 rank promotion!
    s.position.tiles[34].unit->movement = 6;
    const auto cap = execute_movement(s.position, defs, 0, 34, 36, s.battle,
                                      s.battle_random, s.platform_random, true);
    expect(cap.status == MovementStatus::applied, "Narrative v26 capture march must succeed");
    expect(s.position.tiles[36].unit && s.position.tiles[36].unit->cities_captured == 1 &&
               s.position.tiles[36].unit->identity == u_att,
           "Capturing unit cities_captured must increment");
    const auto cap_it = std::find_if(s.position.merit_ledger.begin(), s.position.merit_ledger.end(),
                                     [](const MeritEntry& m) { return m.kind == MeritEventKind::objective_captured; });
    expect(cap_it != s.position.merit_ledger.end() && cap_it->causal_parent_index >= 0 &&
               cap_it->opponent_country == 1 && cap_it->sector == 1,
           "Capture merit must chain causal_parent_index to commander's prior merit");
    expect(s.position.tiles[36].unit->commander->rank == init_rank + 1,
           "Non-HQ commander with >= 20 merit must receive +1 rank promotion");

    // 3. Fighting withdrawal (`force_preserved`) when wounded commanded unit (<= 40% HP) withdraws
    //    from >= 2 visible hostile threats onto friendly supplied city (tile 33)!
    s.position.tiles[36].unit->strength = 45;
    s.position.tiles[36].unit->maximum_strength = 140;
    s.position.tiles[36].unit->movement = 6;
    // Place two hostile infantry adjacent to tile 36 (at 37 and 60) and move to tile 33 (dist 3 -> 0 threats).
    (void)change_territory_owner(s.position, 13 + 1 * 24, 1);
    (void)change_territory_owner(s.position, 12 + 2 * 24, 1);
    (void)add_unit(s, 1, 13 + 1 * 24, 0, 100, 1); // tile 37
    (void)add_unit(s, 1, 12 + 2 * 24, 0, 100, 1); // tile 60
    const auto wdr = execute_movement(s.position, defs, 0, 36, 33, s.battle,
                                      s.battle_random, s.platform_random, false);
    expect(wdr.status == MovementStatus::applied && !wdr.undo.has_value(),
           "Fighting withdrawal with merit must commit and disable undo");
    const auto pres_it = std::find_if(s.position.merit_ledger.begin(), s.position.merit_ledger.end(),
                                      [](const MeritEntry& m) { return m.kind == MeritEventKind::force_preserved; });
    expect(pres_it != s.position.merit_ledger.end() && pres_it->merit_points == 10 &&
               pres_it->causal_parent_index >= 0 && pres_it->opponent_country == 1,
           "Fighting withdrawal from >= 2 visible threats onto supplied city must record force_preserved merit");

    // 4. Pushing commander merit >= 45 grants idempotent +1 nobility_rank AND honors populate source_merit_indices!
    (void)u_def;
    expect(record_war_merit(s.position, MeritEntry{
               2, 0, 201, u_att, MeritEventKind::major_victory, 33, 12, "extra_win:0:201", 1, 1, -1}),
           "Extra merit for nobility threshold must succeed");
    (void)evaluate_national_honors(s.position, 0, 2);
    expect(s.position.tiles[33].unit->commander->rank == init_rank + 1 &&
               s.position.tiles[33].unit->commander->nobility_rank == init_noble + 1,
           "Campaign merit >= 45 must promote nobility_rank +1 while keeping rank promotion idempotent");
    (void)evaluate_national_honors(s.position, 0, 3);
    expect(s.position.tiles[33].unit->commander->rank == init_rank + 1 &&
               s.position.tiles[33].unit->commander->nobility_rank == init_noble + 1,
           "Repeated honor evaluation must never double-promote rank or nobility");
    expect(!s.position.national_honors.empty(), "Expected national honors to be awarded");
    for (const auto& h : s.position.national_honors) {
        expect(!h.source_merit_indices.empty(), "Every national honor must populate source_merit_indices");
    }

    // 5. Cold save/load & validator must preserve every v26 field cleanly.
    s.battle.round = 3;
    const auto encoded = encode_game_save(s, 1, defs);
    const auto decoded = decode_game_save(encoded, s.content_id, defs);
    expect(decoded.state == s, "v26 save/load roundtrip must preserve lineage, causal links, and honor sources");
    persistence::validate_game_state(decoded.state, defs);
}

void test_regional_alliance_keeps_exiled_common_enemy() {
    // P1-2 (Nov 23 rule): Even when a surviving enemy (`3`, e.g., Korea) has 0 owned tiles
    // (`territory_order.empty()`) because its formations are stationed abroad as guest forces,
    // `country_is_defeated(board, 3)` is false — so allies (`1` and `2`) sharing war against `3`
    // MUST NEVER end their alliance under `regional_unification_break`!
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    s.battle.round = 40;
    s.position.countries.at(0).ai_controlled = true;
    s.position.countries.at(1).ai_controlled = true;
    s.position.countries.at(2).ai_controlled = true;
    s.position.countries.at(3).ai_controlled = true;
    s.position.countries.at(3).survival_mode = 2;
    s.position.countries.at(3).territory_order.clear();

    // Place cities for countries 0, 1, 2; initialize diplomacy matrix, then exile country 3 onto ally 0's tile.
    add_city(s, 0, 26, 3);
    add_city(s, 1, 35, 3);
    add_city(s, 2, 38, 3);
    StrategyRandom rng(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, rng);
    s.position.countries.at(3).territory_order.clear();
    // Give country 1 & 2 units; place country 3's guest formation on tile 27 (owned by country 0).
    add_unit(s, 0, 27, 0, 140, 0);
    set_guest_country(s.position, 27, 3);
    add_unit(s, 1, 35, 0, 160, 1);
    add_unit(s, 2, 38, 0, 160, 2);

    expect(!country_is_defeated(s.position, 3), "landless country with living guest formation must remain alive");

    // 1 and 2 are allied; both are at war with exiled 3; 0 is neutral to 1 and 2 (and allied to 3).
    apply_diplomatic_change(s.position, defs, nullptr, 1, 2, DiplomaticStatus::allied, 1, "init");
    apply_diplomatic_change(s.position, defs, nullptr, 1, 3, DiplomaticStatus::war, 1, "init");
    apply_diplomatic_change(s.position, defs, nullptr, 2, 3, DiplomaticStatus::war, 1, "init");
    apply_diplomatic_change(s.position, defs, nullptr, 0, 3, DiplomaticStatus::allied, 1, "init");
    apply_diplomatic_change(s.position, defs, nullptr, 0, 1, DiplomaticStatus::neutral, 1, "init");
    apply_diplomatic_change(s.position, defs, nullptr, 0, 2, DiplomaticStatus::neutral, 1, "init");

    for (int r = 40; r <= 44; ++r) {
        s.battle.round = r;
        evaluate_theater_diplomacy(s.position, defs, s.battle, 1, &rng, nullptr);
        evaluate_theater_diplomacy(s.position, defs, s.battle, 2, &rng, nullptr);
        expect(countries_allied(s.position, 1, 2),
               "Allies sharing a living landless guest-formation enemy must never break their alliance");
    }
}
} // namespace

int main() {
    auto run = [](const char* name, auto fn) {
        try {
            fn();
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string(name) + ": " + e.what());
        }
    };
    try {
        run("test_strategy_random_isolation_and_bounded_floor", test_strategy_random_isolation_and_bounded_floor);
        run("test_diplomatic_contact_identity", test_diplomatic_contact_identity);
        run("test_strategic_review_counts_own_forces", test_strategic_review_counts_own_forces);
        run("test_atomic_diplomatic_change_and_cache", test_atomic_diplomatic_change_and_cache);
        run("test_expired_aid_processing_order", test_expired_aid_processing_order);
        run("test_full_aid_recipient_does_not_consume_diplomacy", test_full_aid_recipient_does_not_consume_diplomacy);
        run("test_conserved_aid_and_multiround_schedule", test_conserved_aid_and_multiround_schedule);
        run("test_commander_synergy_attribution", test_commander_synergy_attribution);
        run("test_commander_changes_applied_orders", test_commander_changes_applied_orders);
        run("test_endgame_alliance_incentives", test_endgame_alliance_incentives);
        if (CandidateDecision::built) run("guest_survival", test_guest_survives_loss_of_last_tile);
        run("test_stationing_and_unification", test_stationing_and_unification);
        run("test_guest_station_recovery", test_guest_station_recovery);
        run("test_host_recovery_after_guest_departure", test_host_recovery_after_guest_departure);
        if (CandidateDecision::built) run("delegated_coastal_march", test_delegated_coastal_march);
        run("test_reserves_report_actual_departures", test_reserves_report_actual_departures);
        run("test_merit_idempotent_honors_and_v21_save", test_merit_idempotent_honors_and_v21_save);
        run("test_autonomous_ai_diplomacy_and_sovereignty", test_autonomous_ai_diplomacy_and_sovereignty);
        run("test_emergent_narrative_v26_merit_promotions_and_lineage", test_emergent_narrative_v26_merit_promotions_and_lineage);
        run("test_regional_alliance_keeps_exiled_common_enemy", test_regional_alliance_keeps_exiled_common_enemy);
        std::cout << "theater-diplomacy-honors: all cases passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
