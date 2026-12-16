#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_combat_forecast.hpp"
#include "rules/ai_execution.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_food_renewal.hpp"
#include "rules/resources.hpp"
#include "rules/ai_service.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/card_action.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/decision_observer.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/territory.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_belief.hpp"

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

    {
        auto trial = defs;
        auto& op = trial.ai_ablation.operator_trial;
        op.fieldworks_check_payer = true;
        op.seat = 1;
        auto cross = f.position;
        auto& n = cross.countries.at(1);
        const auto price = card_cost(defs, fw->card, &cross.tiles.at(11));
        const ResourceAmounts at_floor{55 + price.money, 25 + price.industry, 0};
        const auto plan = [&](const CombatDefinitions& config) {
            return plan_ai_fieldworks(cross, config, 1, f.bounds, 2);
        };
        check(site_sector(cross, 11) == 1 && cross.tiles.at(11).unit->command_sector == 0,
              "Fieldworks on a different sector from the builder");
        const auto integrated = [&]() {
            const CandidateDecision scope(1, true);
            return plan(defs);
        };
        {
            const CandidateDecision scope(1, true);
            const auto account = [&](int card) {
                return production_account(cross, defs, 1, {card, 11, 11, 11, AiPlanKind::card});
            };
            for (const int card : {41, 42, 43, 44, 46}) {
                const auto charge = account(card);
                check(charge.site == 11 && charge.sector == (CandidateDecision::built ? card_sector(cross, card, 11) : 1),
                      "Immediate production must use the account actually charged by that card");
            }
            const auto after = production_account(cross, defs, 1, {0, 11, 8, 11, AiPlanKind::move_card});
            check(after.site == 11 && after.sector == 1 && site_sector(cross, 8) == 0,
                  "Stepping aside vacates the city before recruitment is charged");
            const CandidateDecision other(0, true);
            check(account(41).sector == 1, "A different seat cannot enable the planner's payer check");
        }
        n.sector_budgets.at(0) = at_floor;
        --n.sector_budgets.at(0).money;
        check(plan(defs) == fw && !plan(trial), "A rich site cannot cover the payer's reserve");
        check(integrated().has_value() != CandidateDecision::built, "Reserve short by one money at payer");
        op.seat = 0;
        check(plan(trial) == fw, "Payer experiment must be seat-local");
        op.seat = 1;
        n.sector_budgets.at(0) = at_floor;
        --n.sector_budgets.at(0).industry;
        check(!plan(trial), "Both resources must remain above the reserve");
        check(integrated().has_value() != CandidateDecision::built, "Reserve short by one industry at payer");
        n.sector_budgets.at(0) = at_floor;
        n.sector_budgets.at(1) = {};
        check(!plan(defs) && plan(trial) == fw, "Exact reserve at payer suffices with an empty site budget");
        check((integrated() == fw) == CandidateDecision::built, "Empty site balance is irrelevant to a funded payer");
        auto same = cross;
        same.geographic_sectors.at(11) = 0;
        check(plan_ai_fieldworks(same, trial, 1, f.bounds, 2) == fw &&
              plan_ai_fieldworks(same, defs, 1, f.bounds, 2) == fw, "Local payment stays unchanged");
        const auto before = n.resources;
        const auto purchase = execute_card_purchase(cross, trial, 1, fw->card, 11);
        const auto& paid = cross.countries.at(1);
        check(purchase.purchased && cross.tiles.at(11).installation == fw->card - 41 &&
              paid.sector_budgets.at(0) == ResourceAmounts{55, 25, 0} && paid.sector_budgets.at(1) == ResourceAmounts{} &&
              paid.resources == balance_after_card(before, fw->card, price),
              "The installed card must debit the forecast payer and the treasury exactly once");
    }

    f.position.countries[1].resources = {50, 30, 0};
    f.position.countries[1].sector_budgets[0] = {50, 30, 0};
    check(!plan_ai_fieldworks(f.position, defs, 1, f.bounds, 2).has_value(),
          "Low-treasury AI must not overspend on fieldworks");
}

void test_reviewed_turn_handoff(const CombatDefinitions& definitions) {
    auto cfg = definitions;
    for (int id : {37, 38, 39, 40, 44, 46}) cfg.cards[id] = {CardKind::special, -1, 0, 9999, 9999, 0};
    auto idle = make_board();
    idle.turn.current_country = 0;
    auto& nation = idle.position.countries.at(0);
    nation.ai_controlled = true;
    nation.resources = {};
    nation.sector_budgets.clear();
    nation.army_technology.fill(-1);
    nation.front.reviewed_round = idle.battle.round;
    nation.turn_started = true;
    nation.card_cooldowns[46] = 3;
    idle.position.tiles[7].construction = ConstructionSnapshot{0, 1};
    idle.position.tiles[10].construction = ConstructionSnapshot{0, 1};
    // No mover remains for this saved transport request.
    idle.ai.followup = AiFollowup{AiCommandKind::card, 46, 7, 7, 123};

    static thread_local int seeds = 0;
    struct Restore {
        OperatorEventSink saved = operator_counter;
        ~Restore() { operator_counter = saved; }
    } restore;
    operator_counter = [](int seat, std::string_view event, std::int64_t) {
        if (seat == 0 && event == "local_plan_seed") ++seeds;
    };
    const auto advance = [&](runtime::GameState& w, bool instant) {
        seeds = 0;
        return advance_ai_tick(w.position, cfg, w.battle, w.turn, w.headquarters, w.ai, w.bounds,
                               w.battle_random, w.platform_random, instant, AiPolicy::enhanced, &w.strategy_random);
    };
    for (bool delegated : {false, true}) {
        auto initial = idle;
        initial.position.countries.at(0).ai_controlled = !delegated;
        initial.position.delegated_turn = delegated;
        auto expected = initial;
        expected.ai.followup.reset();
        if constexpr (CandidateDecision::built) {
            const CandidateDecision scope(0, true);
            const auto vis = compute_theater_visibility(initial.position, cfg, 0);
            const auto closing = build_theater_belief_state(initial.position, cfg, initial.battle, 0, vis);
            auto& stored = expected.position.countries.at(0);
            stored.sector_posture_prior = closing.updated_sector_posture_priors;
            stored.observed_contacts = closing.updated_contacts;
        }
        const auto turn = advance_battle_turn(expected.position, cfg, expected.battle, expected.turn,
                                              expected.battle_random, &expected.strategy_random);
        for (bool instant : {false, true}) {
            auto w = initial;
            const auto tick = advance(w, instant);
            check(tick.status == AiTickStatus::country_advanced && tick.turn && tick.continue_ai &&
                      !tick.plan && !tick.action && tick.turn->round_advanced == turn.round_advanced &&
                      w.turn.current_country == 1 && w == expected, "Empty decision must advance exactly once");
            if constexpr (CandidateDecision::built)
                check(seeds == 1, "One reviewed turn handoff must not repeat tactical planning");
        }
    }
    // Rejection at the turn boundary must also roll back the pending-order cleanup.
    auto broken = idle;
    broken.position.countries.at(1).territory_order.push_back(10);
    const auto before = broken;
    bool rejected = false;
    try {
        (void)advance(broken, false);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && broken == before && !CandidateDecision::active(0), "Failed handoff leaked state");
    if constexpr (CandidateDecision::built) check(seeds == 1, "Handoff failure triggered another decision");
}

void test_supplemental_service(CombatDefinitions cfg) {
    auto game = make_board();
    auto& b = game.position;
    auto& n = b.countries.at(1);
    n.army_technology.fill(0);
    n.resources = {500, 100, 250};
    n.sector_budgets[0] = {340, 50, 0};
    n.sector_budgets[1] = {160, 50, 0};
    b.tiles[9].construction = ConstructionSnapshot{0, 2, -1, false, 1};
    b.tiles[11].unit = make_unit(b,1,100);
    b.tiles[11].unit->command_sector = 1;
    b.tiles[11].unit->movement = 0;
    cfg.armies[0].consumption = 4;
    cfg.armies[1].consumption = 184;
    cfg.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    cfg.construction_income[0][1] = {150, 20, 0};
    initialize_dynamic_battlefield(b, cfg);
    const CandidateDecision scope(1,true);
    std::vector<std::uint8_t> visible(b.tiles.size(),1);
    auto test = [&]() { return service::evaluate(b,cfg,1,game.battle.round,n.front,visible); };
    check(!test(), "No service demand");
    b.tiles[8].unit = make_unit(b,0,100);
    const auto before = b;
    auto grant = test();
    check(b == before, "Service query changed source");
    if constexpr (!CandidateDecision::built) {
        check(!grant, "Inactive service");
        return;
    }
    check(grant && grant->source == 9 && grant->card == 0, "No cover for a directly exposed payer");
    visible[8] = 0;
    check(!test(), "Read a hidden threat");
    auto foe = b.tiles[8].unit;
    b.tiles[8].unit.reset();
    check(!test(), "Absence incorrectly generated a defense order");
    b.tiles[8].unit = foe;
    visible[8] = 1;
    n.sector_budgets[1].money = 159;
    check(!test(), "Repeated a unit of cash");
    n.sector_budgets[1].money = 160;
    n.theater_directives[1].budget_floor.industry = 41;
    check(!test(), "Spent earmarked industry");
    n.theater_directives.clear();
    n.ai_controlled = false;
    check(!test(), "Advice used excluded command");
    b.delegated_turn = true;
    check(test().has_value(), "Delegation did not enable protected service");
    b.delegated_turn = false;
    n.ai_controlled = true;
    n.resources.food = 187;
    check(!test(), "One short under market closure");
    n.resources.food = 250;
    // A hostile empty payer can receive its first order only after a
    // refresh. Repeated references to the same site do not double it.
    b.tiles[8].unit.reset();
    b.tiles[8].construction = ConstructionSnapshot{0,2,-1,false,0};
    n.front = {FrontMission::advance,8,1,game.battle.round,game.battle.round};
    auto& d = n.theater_directives[1];
    d.sector = 1;
    d.target = 8;
    d.mission = FrontMission::advance;
    d.reviewed_round = game.battle.round;
    check(service::mandates(b,cfg,1,game.battle.round,n.front,visible).size() == 1, "Repeated priority");
    const auto entry = test();
    check(entry && entry->source == 9, "Lost next-turn capture offer");
    b.tiles[10].unit = std::move(b.tiles[11].unit);
    b.tiles[11].unit.reset();
    check(!test(), "Already covered by a closer worker");
    b.tiles[11].unit = std::move(b.tiles[10].unit);
    b.tiles[10].unit.reset();
    visible[8] = 0;
    check(!test(), "Hidden vacancy");
    visible[8] = 1;
    --d.reviewed_round;
    --n.front.reviewed_round;
    check(!test(), "Unreviewed order");
    ++n.front.reviewed_round;
    b.tiles[8].unit = foe;
    b.tiles[9].construction->level = 1;
    cfg.construction_income[0][0] = {9,20,0};
    b.tiles[15].construction = ConstructionSnapshot{0,2,-1,false,0};
    check(!test(), "Charge exceeds service proceeds");
}

void test_full_inventory(CombatDefinitions cfg) {
    auto state = make_board();
    auto& b = state.position;
    auto& n = b.countries.at(1);
    b.grid = {40,14};
    b.tiles.resize(560);
    b.geographic_sectors.resize(560,1);
    cfg.armies[0].consumption = 10;
    n.resources = {1200,100,resource_cap};
    n.sector_budgets[1] = {1200,100,0};
    b.tiles[10].construction = ConstructionSnapshot{0,2,-1,false,1};
    auto add = [&](int i) {
        auto& tile = b.tiles.at(i);
        tile.active = true;
        tile.country = 1;
        tile.unit = make_unit(b,0,100);
        tile.unit->command_sector = 1;
        n.territory_order.push_back(i);
    };
    for (int i=24; i<364; ++i) add(i);
    check(country_food_consumption(b,cfg,1)==3400 && country_income(b,cfg,1).food==0, "Full store setup");
    const auto ordinary = front_provisions(b,cfg,1);
    check(ordinary && ordinary->kind == AiPlanKind::trade && ordinary->card==3, "Reproduce an uncapped target");
    auto copy = b;
    check(execute_trade(copy,1,10,2,ordinary->card) && copy.countries.at(1).resources.food==resource_cap &&
              copy.countries.at(1).resources.money==1050, "Actual trade must still be legal");
    const CandidateDecision active(1,true);
    if constexpr (!CandidateDecision::built) {
        check(front_provisions(b,cfg,1)==ordinary, "Disabled policy changed");
        return;
    }
    check(!front_provisions(b,cfg,1), "No storage space for an import");
    n.resources.food -= 10;
    const auto plan = front_provisions(b,cfg,1);
    check(plan && plan->kind==AiPlanKind::trade && plan->card==2, "Only ten units fit before settlement");
    copy = b;
    check(execute_trade(copy,1,plan->intermediate,2,plan->card) &&
              copy.countries.at(1).resources.food==resource_cap &&
              copy.countries.at(1).resources.money==1170 &&
              !front_provisions(copy,cfg,1), "Stop when the real balance reaches the ceiling");
    cfg.construction_income[0][1].food = 10;
    check(!front_provisions(b,cfg,1), "Incoming production already fills the store");
    cfg.construction_income[0][1].food = 9;
    check(front_provisions(b,cfg,1)==plan, "One unit of useful storage remains");
    n.resources.money = 500;
    n.sector_budgets[1].money = 500;
    n.resources.food = 6800 - 9 - 100;
    check(front_provisions(b,cfg,1)==ordinary, "Preserve ordinary unbounded selection");
    for (int i=364; i<544; ++i) add(i);
    n.resources.food = resource_cap;
    check(country_food_consumption(b,cfg,1)==5200 && !front_provisions(b,cfg,1), "Two-period target also capped");
}

void test_replacement_purchase(CombatDefinitions cfg) {
    auto game = make_board();
    auto& b = game.position;
    auto& owner = b.countries.at(1);
    owner.army_technology.fill(0);
    owner.resources = {500, 100, 250};
    owner.sector_budgets[0] = {340, 50, 0};
    owner.sector_budgets[1] = {160, 50, 0};
    b.tiles[10].construction = ConstructionSnapshot{0, 2, -1, false, 1};
    b.tiles[11].unit = make_unit(b, 1, 100);
    b.tiles[11].unit->command_sector = 1;
    b.tiles[11].unit->movement = 0;
    cfg.armies[0].consumption = 4;
    cfg.armies[1].consumption = 184;
    cfg.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    for (int id : {37, 38, 39, 40, 44, 46}) cfg.cards[id] = {CardKind::special, -1, 0, 9999, 9999, 0};
    cfg.construction_income[0][1] = {150, 0, 0};
    initialize_dynamic_battlefield(b, cfg);
    owner.front.sector = 1;
    owner.front.target = 10;
    owner.front.mission = FrontMission::defend;
    const auto income = country_income(b, cfg, 1);
    const int use = country_food_consumption(b, cfg, 1);
    const auto regular = [&](unsigned seed) {
        PlatformRandom dice(seed);
        const auto plan = plan_ai_production_category(b, cfg, 1, game.bounds, ai_production_availability(b, cfg, 1),
                                                      AiProductionCategory::land, dice);
        return std::pair{plan, dice.state()};
    };
    check(use == 184 && income.money == 150 && income.food == 0, "Import case setup");
    const auto legacy = regular(1);
    check(!legacy.first && !front_recruitment(b, cfg, 1, owner.front), "Reproduce nominal rejection");
    const CandidateDecision scope(1, true);
    auto renewal = [&] { return FoodRenewal(b, 1, income, use); };
    if constexpr (!CandidateDecision::built) {
        check(!renewal().assess(1, 40, 4).funded() && regular(1) == legacy, "Inactive extension");
        return;
    }
    const auto before = b;
    const auto joint = renewal().assess(1, 40, 4);
    check(joint.funded() && joint.bill.cost == 120 && joint.bill.operations == 4 && joint.closed.paid == 1,
          "Exact closing balance must be admitted");
    check(b == before, "Read-only projection changed source");
    auto paid = b;
    check(execute_card_purchase(paid, cfg, 1, 0, 10).purchased, "Purchase must settle");
    for (int need = 188; need > 0; need -= 50) {
        const auto item = FoodRenewal(paid, 1, income, 188).first_purchase(need);
        check(item && item->first == 10 && item->second == 2 && execute_trade(paid, 1, 10, 2, item->second),
              "Each part of the receipt must actually clear");
    }
    check(sector_funds(paid, 1, 1).money == 0 && paid.countries.at(1).resources == ResourceAmounts{340, 90, 450} &&
          !FoodRenewal(paid, 1, income, 188).first_purchase(1), "No repeated spending or borrowed funds");
    check(country_food_consumption(paid, cfg, 1) == 188 && b == before, "Wrong post-purchase burden");
    owner.sector_budgets[1].money = 159;
    check(!renewal().assess(1, 40, 4).funded(), "One coin short after the hire");
    owner.sector_budgets[1].money = 160;
    owner.theater_directives[1].budget_floor.money = 1;
    check(!renewal().assess(1, 40, 4).funded(), "Spent a protected claim");
    owner.theater_directives.clear();
    owner.resources.food = 187;
    check(!renewal().assess(1, 40, 4).funded(), "Immediate closure lost one unit before settlement");
    owner.resources.food = 250;
    check(!FoodRenewal(b, 1, {119, 0, 0}, use).assess(1, 40, 4).funded(), "Gross receipts cannot renew");
    owner.ai_controlled = false;
    check(!renewal().assess(1, 40, 4).funded(), "Read a market outside the decision's jurisdiction");
    b.delegated_turn = true;
    check(renewal().assess(1, 40, 4).funded(), "Lost a delegated market");
    b.tiles[10].construction->facility = 0;
    check(!renewal().assess(1, 40, 4).funded() && !execute_trade(b, 1, 10, 2, 2), "Stale market quote survived");
}

void test_regular_recruit_upkeep(const CombatDefinitions& defs) {
    auto cfg = defs;
    cfg.armies[0].consumption = 4;
    cfg.armies[1].consumption = 6;
    cfg.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    cfg.cards[15] = {CardKind::recruit, 5, 0, 40, 10, 0};
    for (int id : {37, 38, 39, 40, 44, 46}) cfg.cards[id] = {CardKind::special, -1, 0, 9999, 9999, 0};
    cfg.construction_recruits[0][1] = {{5, 0}, {0, 0}};
    cfg.construction_maximum_level[4] = 3;
    cfg.construction_income[4] = {{0, 0, 6}, {0, 0, 10}, {0, 0, 20}};
    auto game = make_board();
    auto& b = game.position;
    auto& nation = b.countries.at(1);
    nation.army_technology.fill(0);
    nation.resources = {180, 100, 200};
    nation.sector_budgets[0] = nation.sector_budgets[1] = {90, 50, 0};
    b.tiles[10].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    b.tiles[9].construction = ConstructionSnapshot{4, 1, -1, false, 0};
    b.tiles[11].unit = make_unit(b, 0, 100);
    b.tiles[11].unit->movement = 0;
    b.tiles[11].unit->command_sector = 1;
    initialize_dynamic_battlefield(b, cfg);
    b.tiles[9].construction->prosperity = 100;
    check(country_income(b, cfg, 1).food == 9 && country_food_consumption(b, cfg, 1) == 4,
          "Five units of domestic food available");
    const auto bought = [&](int card) {
        auto trial = b;
        const auto offer = quote_recruit(trial, cfg, 1, card, 10);
        check(offer && trial == b && offer->price == ResourceAmounts{40, 10, 0}, "Read-only recruit quote");
        const int before = country_food_consumption(trial, cfg, 1);
        const auto settled = execute_card_purchase(trial, cfg, 1, card, 10);
        check(settled.purchased && settled.recruited && settled.cost == offer->price && trial.tiles[10].unit,
              "Settlement differs from the quote");
        const auto& joined = cfg.armies.at(trial.tiles[10].unit->definition_index);
        check(offer->category == joined.category && offer->recruit == RecruitDefinition{joined.type, joined.grade},
              "Different recruit delivered");
        check(country_food_consumption(trial, cfg, 1) - before == offer->upkeep &&
                  !quote_recruit(trial, cfg, 1, card, 10), "New expense or occupancy differs from the quote");
        const auto& left = trial.countries.at(1).resources;
        check(left.money == 140 && left.industry == 90, "Check the actual debit");
        return country_food_consumption(trial, cfg, 1);
    };
    check(bought(0) == 8 && bought(15) == 10, "Same cost, different food obligations");
    const auto regular = [&](bool enabled, unsigned seed, bool navy = false) {
        CandidateDecision scope(1, enabled);
        PlatformRandom rng(seed);
        const auto plan = plan_ai_production_category(b, cfg, 1, game.bounds, ai_production_availability(b, cfg, 1),
            navy ? AiProductionCategory::navy : AiProductionCategory::land, rng);
        return std::pair{plan, rng.state()};
    };
    const auto legacy = regular(false, 1);
    check(legacy.first && legacy.first->card == 15, "Reproduce the four-food estimate on the old path");
    if constexpr (!CandidateDecision::built) {
        check(regular(true, 1) == legacy, "Disabled build changed the draw or proposal");
        return;
    }
    auto random = game.platform_random;
    const auto chosen = plan_ai_action(b, cfg, game.battle, 1, game.bounds, random, AiPolicy::enhanced);
    check(chosen && chosen->kind == AiPlanKind::card && chosen->card == 0 && chosen->intermediate == 10,
          "Regular production let the more expensive upkeep displace a sustainable recruit");
    check(random.state() == game.platform_random.state(), "Recruitment consumed the settlement stream");
    cfg.construction_recruits[0][1] = {{5, 0}};
    check(!regular(true, 1).first, "No ordinary recruit fits");
    // A higher-valued city with no sustainable grade must not hide a smaller usable site.
    b.tiles[15].construction = b.tiles[10].construction;
    b.tiles[15].construction->level = 1;
    check(can_play_card(b, cfg, 1, 0, 15), "Legal secondary city");
    const auto other = regular(true, 1).first;
    check(other && other->card == 0 && other->intermediate == 15, "Unsustainable site hid a funded city");
    auto entry_rng = game.platform_random;
    const auto entry = plan_ai_action(b, cfg, game.battle, 1, game.bounds, entry_rng, AiPolicy::enhanced);
    check(entry == other && entry_rng.state() == game.platform_random.state(),
          "The normal enhanced planner did not retain the available city");
    auto scheduled = game;
    scheduled.position.countries.at(1).front.reviewed_round = scheduled.battle.round;
    auto instant = scheduled;
    const auto advance = [&](runtime::GameState& w, bool fast) {
        return advance_ai_tick(w.position, cfg, w.battle, w.turn, w.headquarters, w.ai, w.bounds,
                               w.battle_random, w.platform_random, fast, AiPolicy::enhanced, &w.strategy_random);
    };
    const auto tick = advance(scheduled, false);
    check(tick.plan == entry && scheduled.ai.submitted && scheduled.ai.submitted->target == 15 &&
              scheduled.ai.submitted->kind == AiCommandKind::card && !scheduled.position.tiles[15].unit,
          "The ordinary scheduler must queue the funded city without spending in advance");
    const auto settled = settle_ai_command(scheduled.position, cfg, scheduled.battle, scheduled.turn,
                                           scheduled.headquarters, scheduled.ai, scheduled.battle_random,
                                           scheduled.platform_random, AiPolicy::enhanced);
    const auto fast = advance(instant, true);
    check(instant.position.countries.at(1).last_command_instant &&
              !scheduled.position.countries.at(1).last_command_instant, "Preserve the execution mode");
    auto comparable = instant;
    comparable.position.countries.at(1).last_command_instant = false;
    check(std::get<CardPurchaseResult>(settled.action).purchased && fast.status == AiTickStatus::executed &&
              comparable == scheduled && instant.position.tiles[15].unit && !instant.position.tiles[10].unit &&
              country_food_consumption(instant.position, cfg, 1) == 8,
          "Normal and instant execution must settle the same affordable recruit");
    b.tiles[15].construction.reset();
    cfg.armies[1].consumption = 5;
    check(regular(true, 1) == regular(false, 1) && regular(true, 1).first, "Exact fit changed the legacy draw");

    // A catalog with a lighter unit must not inherit the old four-food minimum.
    cfg.armies[0].consumption = 6;
    cfg.armies[1].consumption = 3;
    check(!regular(false, 1).first && regular(true, 1).first && bought(15) == 9, "Use the actual profile");
    cfg.armies[0].consumption = 4;
    cfg.armies[1].consumption = 5;

    // A rejected high grade cannot reduce the sampling chance of the base grade.
    auto elite = cfg.armies[0];
    elite.grade = 1;
    elite.consumption = 8;
    cfg.army_sets.at("fra")[{0, 1}] = {cfg.armies.size()};
    cfg.armies.push_back(elite);
    cfg.cards[1] = {CardKind::recruit, 0, 1, 40, 10, 0};
    cfg.construction_recruits[0][1] = {{0, 1}};
    for (unsigned seed = 1; seed <= 16; ++seed) {
        const auto [plan, state] = regular(true, seed);
        check(plan && plan->card == 0, "Over-budget grade suppressed the affordable grade");
    }

    // With no production and no market, preserve the existing stock exception.
    b.tiles[9].construction.reset();
    nation.resources.food = 11;
    check(!regular(true, 1).first, "Low stock admitted a recruit");
    nation.resources.food = 200;
    check(regular(true, 1) == regular(false, 1) && regular(true, 1).first, "Stock exception was removed");

    // A single port can import 48. Four existing units draw 40, leaving exactly eight.
    cfg.armies[1].consumption = 10;
    for (int tile : {11, 15, 16, 17}) b.tiles[tile].unit = make_unit(b, 1, 100);
    cfg.armies[4].consumption = 8;
    auto ship = cfg.armies[4];
    ship.type = 15;
    ship.consumption = 10;
    cfg.army_sets.at("fra")[{15, 0}] = {cfg.armies.size()};
    cfg.armies.push_back(ship);
    cfg.cards[33] = {CardKind::recruit, 14, 0, 40, 10, 0};
    cfg.cards[34] = {CardKind::recruit, 15, 0, 40, 10, 0};
    cfg.construction_recruits[3] = {{{15, 0}, {14, 0}}};
    cfg.construction_income[3] = {{0, 0, 0}};
    b.tiles[10].construction = ConstructionSnapshot{3, 1, -1, false, 1};
    initialize_dynamic_battlefield(b, cfg);
    nation.resources.food = 2000;
    check(bought(33) == 48 && bought(34) == 50, "Port obligations");
    int light = 0, skipped = 0;
    for (unsigned seed = 1; seed <= 40; ++seed) {
        const auto [plan, state] = regular(true, seed, true);
        if (!plan) ++skipped;
        else if (plan->card == 33) ++light;
        else check(false, "Ship exceeded the single-port import budget");
    }
    check(light && skipped, "Keep the normal card 33 chance of declining the ship");
}

void test_recruitment_site_eligibility(const CombatDefinitions& defs) {
    auto cfg = defs;
    cfg.armies[0].consumption = 4;
    cfg.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    cfg.cards[15] = {CardKind::recruit, 5, 0, 40, 10, 0};
    cfg.construction_recruits[0][1] = {{5, 0}};
    cfg.construction_income[0][1].food = 30;
    for (int id : {37, 38, 39, 40, 44, 46}) cfg.cards[id] = {CardKind::special, -1, 0, 9999, 9999, 0};
    auto game = make_board();
    auto& b = game.position;
    b.countries.at(1).army_technology.fill(0);
    b.geographic_sectors[10] = 0;
    b.tiles[10].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    b.tiles[10].objective = 1;
    b.tiles[15].construction = ConstructionSnapshot{0, 1, -1, false, 0};
    initialize_dynamic_battlefield(b, cfg);
    const auto choose = [&](const CombatSnapshot& board, bool enabled) {
        CandidateDecision scope(1, enabled);
        PlatformRandom dice(1);
        const auto plan = plan_ai_production_category(board, cfg, 1, game.bounds, {},
                                                     AiProductionCategory::land, dice);
        return std::pair{plan, dice.state()};
    };
    const auto initial = quote_recruit(b, cfg, 1, 15, 10);
    check(initial && !quote_recruit(b, cfg, 0, 15, 10) && !quote_recruit(b, cfg, 1, 44, 10) &&
              !quote_recruit(b, cfg, 1, 999, 10) && !quote_recruit(b, cfg, 1, 15, -1),
          "Reject foreign sites, non-recruit cards and absent inputs");
    const auto original = choose(b, false);
    check(original.first && original.first->intermediate == 10 && choose(b, true) == original,
          "Keep the legal preferred site and its original draw");
    const auto check_other = [&](const CombatSnapshot& board, const char* message) {
        check(!can_play_card(board, cfg, 1, 15, 10) && can_play_card(board, cfg, 1, 0, 15),
              "Exactly the lower-ranked site must be usable");
        check(!quote_recruit(board, cfg, 1, 15, 10) && quote_recruit(board, cfg, 1, 0, 15),
              "A quote must respect the active sector, population, garrison and cooldown");
        const auto plan = choose(board, true).first;
        if constexpr (!CandidateDecision::built) {
            check(choose(board, true) == choose(board, false), "Disabled site selection changed");
            return;
        }
        check(plan && plan->kind == AiPlanKind::card && plan->intermediate == 15 && plan->card == 0, message);
        auto paid = board;
        const auto& funds = board.countries.at(1).sector_budgets;
        check(execute_card_purchase(paid, cfg, 1, plan->card, plan->intermediate).purchased,
              "Alternative failed at settlement");
        const auto& left = paid.countries.at(1).sector_budgets;
        check(left.at(0) == funds.at(0) && left.at(1).money == funds.at(1).money - 40 &&
                  left.at(1).industry == funds.at(1).industry - 10 &&
                  paid.tiles[10].unit == board.tiles[10].unit, "Wrong local budget or garrison modified");
    };
    auto test = b;
    test.countries.at(1).sector_budgets.at(0).money = 39;
    check_other(test, "An unfunded sector hid an affordable alternative");
    const auto changed = test;
    check(!execute_card_purchase(test, cfg, 1, 15, 10).purchased && test == changed,
          "A previous quote must not authorize spending after the budget changes");
    test = b;
    test.countries.at(1).card_cooldowns.at(15) = 2;
    check_other(test, "A cooling-down card took a site");
    test = b;
    test.tiles[10].construction->population = 80;
    check_other(test, "Insufficient population hid a staffed alternative");
    test = b;
    test.tiles[10].unit = make_unit(test, 0, 40);
    check_other(test, "A garrison excluded a legal empty city");
    set_guest_country(test, 10, 0);
    check_other(test, "A guest must not be moved or recruited over");
    test.tiles[15].construction->durability = 10;
    check(!choose(test, true).first, "No valid site must leave the scheduler free to continue");
}

void test_sector_purchase_without_national_target(const CombatDefinitions& defs) {
    auto game = make_board();
    auto& b = game.position;
    auto cfg = defs;
    cfg.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    // The general production fallback inspects the full fortress, upgrade and transport catalog.
    for (int id : {37, 38, 39, 40, 44, 46}) cfg.cards[id] = {CardKind::special, -1, 0, 9999, 9999, 0};
    b.tiles[10].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    b.countries.at(1).army_technology.fill(0);
    b.tiles[11].unit = make_unit(b, 0, 100);
    b.tiles[11].unit->command_sector = 1;
    initialize_dynamic_battlefield(b, cfg);
    // Keep the existing marketless ration-reform priority out of this fixture.
    b.countries.at(1).resources.money = 180;
    b.countries.at(1).sector_budgets[0].money = 90;
    b.countries.at(1).sector_budgets[1].money = 90;
    check(!front_provisions(b, cfg, 1), "Local recruitment fixture must not preempt a ration decision");
    JointCandidate candidate;
    TheaterDirective empty;
    empty.sector = 0;
    empty.priority = 95;
    empty.mission = FrontMission::defend;
    empty.committed_round = empty.reviewed_round = game.battle.round;
    auto local = empty;
    local.sector = 1;
    local.priority = 80;
    local.target = 10;
    candidate.directives = {empty, local};
    commit_theater_joint_candidate(b, cfg, game.battle, 1, {}, &candidate);
    const auto& order = b.countries.at(1).front;
    check(order.target < 0 && b.countries.at(1).theater_directives.at(1).target == 10,
          "A national vacancy must coexist with the current local order");
    const auto purchase = front_recruitment(b, cfg, 1, order);
    check(purchase && purchase->kind == AiPlanKind::card && purchase->intermediate == 10 &&
              can_play_card(b, cfg, 1, purchase->card, 10), "A legal local recruit must be available");
    const auto plan = [&](const auto& board, int seat) {
        auto test = cfg;
        test.ai_ablation.operator_trial.seat = seat;
        test.ai_ablation.operator_trial.local_recruitment = seat >= 0;
        auto rng = game.platform_random;
        return plan_ai_action(board, test, game.battle, 1, game.bounds, rng, AiPolicy::enhanced);
    };
    const auto action = plan(b, 1);
    check(action == purchase, "Independent theater recruitment must reach the enhanced AI");
    check(plan(b, -1) == plan(b, 0), "The trial cannot affect another country");
    auto priority = b;
    priority.countries.at(1).resources.money = 500;
    priority.countries.at(1).sector_budgets[0].money = 250;
    priority.countries.at(1).sector_budgets[1].money = 250;
    const auto provisions = front_provisions(priority, cfg, 1);
    check(provisions && plan(priority, 1) == provisions && plan(priority, -1) == provisions,
          "The local order cannot displace an existing ration or market decision");
    auto copy = b;
    auto& n = copy.countries.at(1);
    n.resources.food = 0;
    check(plan(copy, 1) == plan(copy, -1), "Do not bypass the ration guard");
    copy = b;
    copy.countries.at(1).theater_directives.at(1).reviewed_round--;
    check(plan(copy, 1) == plan(copy, -1), "Ignore expired local reviews");
    copy = b;
    copy.countries.at(1).theater_directives.at(1).target = -1;
    check(plan(copy, 1) == plan(copy, -1), "No anchor, no local purchase");
    copy = b;
    copy.countries.at(1).front.target = 10;
    copy.countries.at(1).front.sector = 1;
    check(plan(copy, 1) == plan(copy, -1), "Preserve an active national front");
    auto paid = b;
    const auto prior = sector_funds(b, 1, 1);
    const auto other = sector_funds(b, 1, 0);
    check(execute_card_purchase(paid, cfg, 1, action->card, action->intermediate).purchased &&
              paid.tiles[10].unit && sector_funds(paid, 1, 0) == other &&
              sector_funds(paid, 1, 1).money == prior.money - 40 &&
              sector_funds(paid, 1, 1).industry == prior.industry - 10,
          "Use the normal purchase path and charge only the recruiting sector");
}

void test_settled_followup(const CombatDefinitions& defs) {
    auto start = make_board();
    start.position.tiles[7].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    start.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    start.position.tiles[8].unit = make_unit(start.position, 0, 100);
    start.position.tiles[10].unit = make_unit(start.position, 0, 100);
    initialize_dynamic_battlefield(start.position, defs);
    const auto id = start.position.tiles[10].unit->identity;
    start.ai.submitted = AiCommand{AiCommandKind::move, 1, -1, 10, 9, 0, false};
    start.ai.followup = AiFollowup{AiCommandKind::attack, -1, 9, 8, id};
    const auto result = settle_ai_command(start.position, defs, start.battle, start.turn, start.headquarters,
                                          start.ai, start.battle_random, start.platform_random);
    check(std::get<MovementResult>(result.action).status == MovementStatus::applied &&
          start.position.tiles[9].unit->identity == id, "Expected an actual movement before follow-up");
    auto run = [&](int seat, int morale, bool instant, bool pending, bool fast) {
        auto g = start;
        if (fast) g.position.countries.at(1).front.reviewed_round = g.battle.round;
        auto config = defs;
        auto& trial = config.ai_ablation.operator_trial;
        trial.seat = seat;
        trial.check_followup_attack = true;
        // Force a stale cache, as when a post-move morale update breaks the unit.
        auto& actor = g.position.tiles[9].unit.value();
        actor.morale = morale;
        actor.attack_available_cached = true;
        if (!pending) g.ai.followup.reset();
        const auto tick = advance_ai_tick(g.position, config, g.battle, g.turn, g.headquarters, g.ai, g.bounds,
                                          g.battle_random, g.platform_random, instant, AiPolicy::enhanced);
        const bool queued = g.ai.submitted && g.ai.submitted->source == 9 && g.ai.submitted->target == 8;
        const bool executed = tick.action && tick.action->command.source == 9 && tick.action->command.target == 8;
        if (seat == 1 && morale == -3) check(!queued && !executed, "Cannot issue a broken unit's follow-up");
        if (morale == -2) check(queued && !tick.plan && !g.ai.followup, "Retain a legal attack");
        if (seat == 0 && !CandidateDecision::built) check(queued && !tick.plan, "Peer retains legacy submission");
        if (morale == -3 && CandidateDecision::built)
            check(!queued && !executed, "Candidate must recheck every enhanced seat");
        return g;
    };
    for (bool fast : {false, true}) {
        check(run(1, -3, false, true, fast) == run(1, -3, false, false, fast),
              "Invalid continuation must match normal replanning with identical RNG");
        (void)run(1, -2, false, true, fast);
        (void)run(0, -3, false, true, fast);
        if (CandidateDecision::built)
            check(run(-1, -3, false, true, fast) == run(-1, -3, false, false, fast),
                  "Production follow-up needs no experiment seat");
    }
    check(run(1, -3, true, true, false) == run(1, -3, true, false, false),
          "Invalid instant continuation must match fresh planning and settlement");
    if (CandidateDecision::built) {
        auto delegated = [&](int reason, bool instant, bool pending) {
            auto g = start;
            g.position.countries.at(1).ai_controlled = false;
            g.position.delegated_turn = true;
            g.position.countries.at(1).front.reviewed_round = g.battle.round;
            auto& actor = *g.position.tiles[9].unit;
            actor.command_sector = reason == 2 ? 0 : 1;
            if (reason == 1) actor.identity = allocate_unit_identity(g.position);
            if (reason == 3) g.position.countries.at(0).relationship_group = 2;
            if (!pending) g.ai.followup.reset();
            const auto tick = advance_ai_tick(g.position, defs, g.battle, g.turn, g.headquarters, g.ai, g.bounds,
                                              g.battle_random, g.platform_random, instant, AiPolicy::enhanced,
                                              &g.strategy_random);
            if (reason == 0)
                check(!tick.plan && !g.ai.followup && (instant ? bool(tick.action) : bool(g.ai.submitted)),
                      "Legal delegated follow-up was lost");
            return g;
        };
        for (bool instant : {false, true}) {
            (void)delegated(0, instant, true);
            for (int reason : {1, 2, 3})
                check(delegated(reason, instant, true) == delegated(reason, instant, false),
                      "Replaced, unauthorized or non-hostile follow-up bypassed replanning");
        }
        check(!CandidateDecision::active(1), "Candidate leaked to the next caller");
    }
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

void test_v33_topconf_tactics_garrison_and_delegated_save(const CombatDefinitions& defs) {
    // 1. Sister-theater delegated_turn repair & submitted AI command save validation
    auto del = make_board();
    del.content_id = "dynamic-tactics-v33";
    del.position.city_industry = true;
    del.position.countries.at(0).ai_controlled = false;
    del.position.countries.at(0).resources = {600, 360, 400};
    del.battle.command_centers = {6, 11};
    del.position.player_sector = 0;
    del.position.delegated_turn = true;
    del.position.geographic_sectors.assign(del.position.tiles.size(), 0);
    for (int i = 9; i < static_cast<int>(del.position.tiles.size()); ++i) {
        del.position.geographic_sectors[i] = 1; // sister AI theater
    }
    change_territory_owner(del.position, 10, 0);
    del.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(del.position, defs);
    del.position.tiles[10].construction->durability = 22; // severely damaged sister-theater city

    const auto repair_plan = plan_ai_repair(del.position, defs, 0, del.bounds);
    check(repair_plan && repair_plan->kind == AiPlanKind::repair && repair_plan->intermediate == 10,
          "plan_ai_repair must locate damaged sister-theater city");

    // Verify full plan_ai_action + advance_ai_tick in delegated_turn issues repair on sister theater
    del.turn.current_country = 0;
    const auto chosen_action = plan_ai_action(del.position, defs, del.battle, 0, del.bounds, del.platform_random, AiPolicy::enhanced);
    check(chosen_action && chosen_action->kind == AiPlanKind::repair && chosen_action->intermediate == 10,
          "Sister AI theater in delegated_turn must be allowed to execute plan_ai_repair");

    const auto tick = advance_ai_tick(del.position, defs, del.battle, del.turn, del.headquarters, del.ai, del.bounds,
                                      del.battle_random, del.platform_random, false, AiPolicy::enhanced);
    check(tick.status == AiTickStatus::submitted && del.ai.submitted &&
              del.ai.submitted->kind == AiCommandKind::repair && del.ai.submitted->target == 10,
          "advance_ai_tick must submit sister-theater repair command in delegated_turn");

    // Verify save roundtrip while ai.submitted holds a delegated_turn sister-theater site order
    const auto saved_bytes = encode_game_save(del, 4, defs);
    const auto loaded = decode_game_save(saved_bytes, del.content_id, defs);
    check(loaded.state.ai.submitted.has_value() &&
              loaded.state.ai.submitted->kind == AiCommandKind::repair &&
              loaded.state.ai.submitted->target == 10,
          "Submitted sister-theater repair order during delegated_turn must pass save validation roundtrip");

    // 2. PGS Ranged-Clear -> Melee-Occupy same-turn city capture ordering
    auto cap = make_board();
    cap.position.tiles[9].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(cap.position, defs);
    cap.turn.current_country = 0;
    change_territory_owner(cap.position, 9, 1);
    cap.position.tiles[9].unit = make_unit(cap.position, 0, 18);  // low-HP garrison inside enemy city
    cap.position.tiles[7].unit = make_unit(cap.position, 3, 130); // ranged artillery at distance 2 (can kill 18 HP!)
    cap.position.tiles[8].unit = make_unit(cap.position, 0, 110); // unmoved melee infantry adjacent to city (can occupy!)
    const auto clear_first = better_opening_shot(cap.position, cap.position, defs, 0, 8, 8, 9);
    check(clear_first && clear_first->kind == AiPlanKind::attack && clear_first->source == 7 && clear_first->intermediate == 9,
          "PGS opening planner must fire ranged unit first to clear city so adjacent unmoved melee unit can occupy on same turn");

    // 3. Threatened non-capital city garrison retention under city_industry && dynamic_battlefield
    auto hold = make_board();
    hold.position.city_industry = true;
    hold.position.tiles[8].construction = ConstructionSnapshot{0, 3, -1, false, 0}; // non-capital city
    initialize_dynamic_battlefield(hold.position, defs);
    hold.position.tiles[8].country = 0;
    hold.position.tiles[8].unit = make_unit(hold.position, 0, 100);
    change_territory_owner(hold.position, 9, 1);
    hold.position.tiles[9].unit = make_unit(hold.position, 0, 120); // adjacent hostile infantry ready to walk in!
    check(reserve_ai_garrison(hold.position, defs, 8, true),
          "Garrison inside threatened non-capital city must hold walls instead of vacating city for free");
}

void test_v33_global_longgame_logistics_and_player_front(const CombatDefinitions& defs) {
    // 1. plan_player_sector_front must ignore cross-sea island objective and target reachable continental enemy city
    auto pf = make_board();
    pf.position.city_industry = true;
    pf.position.player_sector = 0;
    // Carve a sea channel across column 2 separating col 0..1 from col 3..5 except row 3 land bridge
    pf.position.tiles[2].terrain_id = 1;  // (0,2) sea
    pf.position.tiles[8].terrain_id = 1;  // (1,2) sea
    pf.position.tiles[14].terrain_id = 1; // (2,2) sea
    pf.position.tiles[20].terrain_id = 1; // (3,2) sea -> full strait separating West (col 0..1) from East (col 3..5)!
    // Place high-value cross-sea island objective at tile 3 (East side, unreachable by un-embarked infantry)
    change_territory_owner(pf.position, 3, 1);
    pf.position.tiles[3].objective = 1;
    pf.position.tiles[3].construction = ConstructionSnapshot{0, 4, 0, false, 0};
    // Place reachable enemy city on West side at tile 13 (col 1, row 2 — same dry-land component as player infantry at 6!)
    change_territory_owner(pf.position, 13, 1);
    pf.position.tiles[13].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    pf.position.tiles[6].country = 0;
    pf.position.tiles[6].unit = make_unit(pf.position, 0, 120); // un-embarked infantry in player_sector 0
    initialize_dynamic_battlefield(pf.position, defs);

    const auto psec_front = plan_player_sector_front(pf.position, defs, pf.battle, 0);
    check(psec_front.mission == FrontMission::advance && psec_front.target == 13,
          "plan_player_sector_front must reject cross-sea island 3 and select reachable continental enemy city 13");

    // 2. Idle AI sector gold clawback (>380) + market-sector grain-import funding under approaching food shortage
    auto econ = make_board();
    auto econ_defs = defs;
    econ_defs.armies[0].consumption = 4;
    econ.position.city_industry = true;
    econ.position.countries.at(1).ai_controlled = true;
    econ.position.countries.at(1).resources = {900, 300, 12}; // high gold, critically low food!
    econ.position.countries.at(1).sector_budgets[0] = {10, 20, 0};  // market sector (0 units, starved of gold)
    econ.position.countries.at(1).sector_budgets[1] = {750, 220, 0}; // idle hoarding sector (>380 gold)
    change_territory_owner(econ.position, 1, 1);
    econ.position.tiles[1].construction = ConstructionSnapshot{0, 3, -1, false, 1}; // facility == 1 market in sector 0!
    econ.position.tiles[10].country = 1;
    econ.position.tiles[10].unit = make_unit(econ.position, 0, 120); // army in sector 1 consuming food (upkeep = 4)
    econ.position.tiles[10].unit->command_sector = 1;
    initialize_dynamic_battlefield(econ.position, econ_defs);

    allocate_theater_income(econ.position, econ_defs, 1, {40, 10, 0}, false);
    check(econ.position.countries.at(1).sector_budgets.at(0).money >= 150,
          "allocate_theater_income must sweep idle sector gold and fund market sector (>=150) when rations run low");

    // 3. Marketless Malthusian ration guard prevents recruiting into permanent famine
    auto fam = make_board();
    auto fam_defs = defs;
    fam_defs.armies[0].consumption = 4;
    fam_defs.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    fam.position.city_industry = true;
    fam.position.countries.at(1).ai_controlled = true;
    fam.position.countries.at(1).army_technology.fill(0);
    fam.position.countries.at(1).resources = {500, 200, 6}; // food=6, food_inc=0, upkeep=4 -> next_food=6 >= 4, but unsustainable!
    fam.position.countries.at(1).sector_budgets[1] = {300, 120, 0};
    fam.position.tiles[10].country = 1;
    fam.position.tiles[10].construction = ConstructionSnapshot{0, 2, -1, false, 0}; // empty city, facility == 0 (no market!)
    fam.position.tiles[11].country = 1;
    fam.position.tiles[11].unit = make_unit(fam.position, 0, 100); // upkeep = 4
    fam.position.tiles[11].unit->command_sector = 1;
    initialize_dynamic_battlefield(fam.position, fam_defs);
    FrontOrder fam_order{};
    fam_order.mission = FrontMission::advance;
    fam_order.target = 9;
    fam_order.sector = 1;
    check(!front_recruitment(fam.position, fam_defs, 1, fam_order).has_value(),
          "Marketless nation with low food reserve must refuse unsustainable recruitment that triggers famine");

    // 4. Even WITH an un-upgraded farm (type==4, level==1 < max_level), marketless nation refuses over-recruitment
    //    until farm is actually upgraded, and front_provisions proactively selects farm upgrade (card 44).
    fam_defs.construction_maximum_level[4] = 3;
    fam_defs.construction_income[4] = {{0, 0, 4}, {0, 0, 8}, {0, 0, 12}}; // level 1 = 4 food/turn == current upkeep (4)
    fam_defs.cards[44] = {CardKind::special, -1, 0, 50, 20, 0};
    fam.position.geographic_sectors.assign(fam.position.tiles.size(), 1);
    fam.position.countries.at(1).resources = {450, 150, 40}; // plenty of gold & current rations (>= 3*upkeep), but at ceiling!
    fam.position.tiles[9].construction = ConstructionSnapshot{4, 1, -1, false, 0}; // un-upgraded level-1 farm (9%6==3, already owned by 1)!
    initialize_dynamic_battlefield(fam.position, fam_defs);
    check(!front_recruitment(fam.position, fam_defs, 1, fam_order).has_value(),
          "Un-upgraded farm must NOT bypass Malthusian carrying-capacity limit before actual farm upgrade");
    const auto prov = front_provisions(fam.position, fam_defs, 1);
    check(prov.has_value() && prov->kind == AiPlanKind::card && prov->card == 44 && prov->intermediate == 9,
          "Marketless nation at carrying-capacity ceiling with >=240 gold must proactively upgrade farm (card 44)");

    if constexpr (CandidateDecision::built) {
        auto farms = fam.position;
        CandidateDecision active(1, true);
        farms.tiles[15].construction = farms.tiles[9].construction;
        auto& damaged = *farms.tiles[9].construction;
        auto& intact = *farms.tiles[15].construction;
        damaged.durability = 30;
        damaged.prosperity = 50;
        intact.durability = intact.prosperity = 100;
        const auto gain = [&](int tile) {
            auto copy = farms;
            check(execute_card_purchase(copy, fam_defs, 1, 44, tile).purchased, "farm control purchase");
            return country_income(copy, fam_defs, 1).food - country_income(farms, fam_defs, 1).food;
        };
        check(gain(9) == 3 && gain(15) == 6, "same-price farm settlement differs with condition");
        const auto choice = front_provisions(farms, fam_defs, 1);
        check(choice && choice->card == 44 && choice->intermediate == 15,
              "upgrade quote ignored the actual food gain");
        std::swap(damaged, intact);
        const auto swapped = front_provisions(farms, fam_defs, 1);
        check(swapped && swapped->intermediate == 9, "farm gain follows condition, not tile order");
    }

    // 5. Island home-theater advisor projects across sea channel toward coastal enemy city + cylindrical seam threat
    auto isl = make_board();
    isl.position.city_industry = true;
    isl.position.grid.wrap_east_west = true;
    isl.position.player_sector = 0;
    for (int col = 0; col < isl.position.grid.width; ++col) {
        isl.position.tiles[2 * isl.position.grid.width + col].terrain_id = 1; // full horizontal sea channel!
    }
    isl.position.tiles[1].country = 0;
    isl.position.tiles[1].construction = ConstructionSnapshot{0, 4, 0, false, 1}; // island home capital
    isl.position.tiles[2].country = 0;
    isl.position.tiles[2].unit = make_unit(isl.position, 0, 140); // un-embarked home-island infantry!
    isl.position.tiles[2].unit->command_sector = 0;
    const int coast_foe = 3 * isl.position.grid.width + 2; // coastal enemy city across the sea channel
    change_territory_owner(isl.position, coast_foe, 1);
    isl.position.tiles[coast_foe].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(isl.position, defs);
    const auto isl_order = plan_player_sector_front(isl.position, defs, isl.battle, 0);
    check(isl_order.mission == FrontMission::advance && isl_order.target == coast_foe,
          "Island player_sector without same-landmass enemies must target overseas coastal enemy city instead of idling");

    // Cylindrical seam check: tile 0 (col 0, row 0) vs tile width-1 (col width-1, row 0) under city_industry + wrap_east_west
    isl.position.tiles[0].country = 0;
    isl.position.tiles[0].unit = make_unit(isl.position, 0, 120);
    const int seam_foe = isl.position.grid.width - 1;
    isl.position.tiles[seam_foe].country = 1;
    isl.position.tiles[seam_foe].unit = make_unit(isl.position, 0, 150);
    const int seam_threat = ai_nearby_threat(isl.position, defs, 0, {0, 0, isl.position.grid.width, isl.position.grid.height});
    check(seam_threat > 0, "ai_nearby_threat must detect hostile unit across x=0 / x=width-1 Pacific seam");
}

void test_v33_r5_mobile_standoff_breach_and_carrying_cap(const CombatDefinitions& defs) {
    // 1. Mobile Standoff Breach Sequencing: siege artillery screened 1 hex out of firing range (tile 7, dist 3 from tile 10)
    //    moves forward to tile 8 (dist 2 standoff!) and bombards fortified target (tile 10) BEFORE melee vanguard (tile 9) charges!
    auto sb = make_board();
    sb.turn.current_country = 0;
    change_territory_owner(sb.position, 9, 0);
    change_territory_owner(sb.position, 10, 1);
    sb.position.tiles[10].country = 1;
    sb.position.tiles[10].construction = ConstructionSnapshot{0, 3, -1, false, 0};
    initialize_dynamic_battlefield(sb.position, defs);
    sb.position.tiles[10].construction->durability = 76; // 1 artillery volley breaches 70% tier!
    sb.position.tiles[10].unit = make_unit(sb.position, 0, 85);
    sb.position.tiles[7].unit = make_unit(sb.position, 3, 120); // mobile siege artillery at dist 3 (out of stationary range 2!)
    sb.position.tiles[7].unit->movement = 6;
    sb.position.tiles[9].unit = make_unit(sb.position, 2, 105); // vanguard cavalry at dist 1
    sb.position.tiles[9].unit->movement = 6;

    const auto mobile_open = better_opening_shot(sb.position, sb.position, defs, 0, 9, 9, 10);
    check(mobile_open.has_value() && mobile_open->kind == AiPlanKind::move_attack &&
              mobile_open->source == 7 && mobile_open->intermediate == 8 && mobile_open->destination == 10,
          "Mobile standoff breach planner must advance screened artillery (7->8) to bombard fortified target (10) before melee assault");

    // Same-economy algorithmic ablation (`disable_breach_sequencing`) suppresses breach coordination without altering unit costs/stats:
    auto ablated_defs = defs;
    ablated_defs.ai_ablation.disable_breach_sequencing = true;
    check(!better_opening_shot(sb.position, sb.position, ablated_defs, 0, 9, 9, 10).has_value(),
          "disable_breach_sequencing ablation must isolate combined-arms sequencing cleanly at identical unit costs");

    // 2. Dormans [P11] Maritime-Import Carrying-Capacity Cap: a 1-port-market nation cannot bloat upkeep > food_inc + 48
    auto cap = make_board();
    cap.position.city_industry = true;
    cap.position.geographic_sectors.assign(cap.position.tiles.size(), 0);
    auto cap_defs = defs;
    cap_defs.armies[0].consumption = 4;
    cap_defs.construction_income[3] = {{15, 5, 0}, {25, 10, 0}, {35, 15, 0}};
    cap_defs.construction_recruits[0] = {{{0, 0}}};
    cap_defs.construction_recruits[3] = {{}, {}};
    cap_defs.cards[0] = {CardKind::recruit, 0, 0, 30, 5, 0};
    cap.position.tiles[0].country = 0;
    cap.position.tiles[0].construction = ConstructionSnapshot{0, 1, -1, false, 0}; // vacant recruit city
    cap.position.tiles[1].country = 0;
    cap.position.tiles[1].construction = ConstructionSnapshot{3, 2, -1, false, 1}; // 1 single port market (cap = +48)
    cap.position.countries.at(0).resources = {900, 300, 600};
    cap.position.countries.at(0).sector_budgets[0] = {900, 300, 0};
    // Place enough units on valid 6x4 tiles (13 units * 4 = 52 upkeep > 0 + 48!)
    for (int tid : {2, 3, 4, 6, 7, 8, 12, 13, 14, 18, 19, 20, 21}) {
        change_territory_owner(cap.position, tid, 0);
        cap.position.tiles[tid].unit = make_unit(cap.position, 0, 100);
    }
    change_territory_owner(cap.position, 5, 1);
    cap.position.tiles[5].construction = ConstructionSnapshot{0, 2, -1, false, 0};
    initialize_dynamic_battlefield(cap.position, cap_defs);
    FrontOrder cap_order{};
    cap_order.mission = FrontMission::advance;
    cap_order.target = 5;
    cap_order.sector = 0;
    check(!front_recruitment(cap.position, cap_defs, 0, cap_order).has_value(),
          "Single-port-market nation exceeding food_inc + 48 upkeep must halt peacetime recruitment bloat");
}

} // namespace

int main() {
    const char* stage = "make_defs";
    try {
        const auto defs = make_defs();
        stage = "test_reviewed_turn_handoff";
        test_reviewed_turn_handoff(defs);
        stage = "test_recruitment_site_eligibility";
        test_recruitment_site_eligibility(defs);
        stage = "test_regular_recruit_upkeep";
        test_regular_recruit_upkeep(defs);
        stage = "full_inventory";
        test_full_inventory(defs);
        stage = "replacement_purchase";
        test_replacement_purchase(defs);
        stage = "test_supplemental_service";
        test_supplemental_service(defs);
        stage = "test_sector_purchase_without_national_target";
        test_sector_purchase_without_national_target(defs);
        stage = "test_settled_followup";
        test_settled_followup(defs);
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
        stage = "test_v33_topconf_tactics_garrison_and_delegated_save";
        test_v33_topconf_tactics_garrison_and_delegated_save(defs);
        stage = "test_v33_global_longgame_logistics_and_player_front";
        test_v33_global_longgame_logistics_and_player_front(defs);
        stage = "test_v33_r5_mobile_standoff_breach_and_carrying_cap";
        test_v33_r5_mobile_standoff_breach_and_carrying_cap(defs);
        std::cout << "dynamic-ai-tactics tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED at " << stage << ": " << e.what() << '\n';
        return 1;
    }
}
