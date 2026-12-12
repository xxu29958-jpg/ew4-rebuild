#include "persistence/game_save.hpp"
#include "runtime/new_game.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/attack_action.hpp"
#include "rules/card_action.hpp"
#include "rules/ai_execution.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/territory.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include "rules/ai_engagement.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

CombatDefinitions definitions() {
    CombatDefinitions d;
    d.armies = {{0, ArmyCategory::infantry, 0, 10, 10, 0, 1, 1, 100, 3},
                {6, ArmyCategory::cavalry, 0, 10, 10, 0, 1, 1, 100, 3}};
    d.terrain_type_by_id[0] = 0;
    d.terrain_movement[0] = 1;
    d.terrain_penalties[0] = {0, 0, 0};
    d.installation_penalties[0] = {0, 0, 0};
    d.construction_avoid[0] = {0, 0};
    d.construction_supply[0] = {15, 24};
    d.commanders[10] = {{31, -1, -1, -1}};
    d.commanders[11] = {{32, -1, -1, -1}};
    return d;
}

void place(CombatSnapshot& p, int tile, int strength) {
    auto& unit = p.tiles[tile].unit.emplace(CombatUnitSnapshot{0, strength, 100, 0, 0, 0, {}});
    unit.identity = allocate_unit_identity(p);
    unit.movement = 3;
}

runtime::GameState battle(BattleRuleset edition) {
    runtime::GameState state;
    state.content_id = "local-battle-rules-test";
    auto& p = state.position;
    p.ruleset = edition;
    p.grid = {9, 1};
    p.tiles.resize(9);
    p.countries.emplace(0, CombatCountrySnapshot{1, false, 0});
    p.countries.emplace(1, CombatCountrySnapshot{2, true, 0});
    for (auto& [id, owner] : p.countries) {
        (void)id;
        owner.survival_mode = 1;
        owner.card_cooldowns.fill(-1);
    }
    for (int id = 0; id < 9; ++id) {
        int country = id == 4 || id == 8 ? 1 : 0;
        auto& tile = p.tiles[id];
        tile.active = true;
        tile.country = country;
        tile.movement_cost = 1;
        p.countries.at(country).territory_order.push_back(id);
    }
    place(p, 3, 100);
    place(p, 4, 100);
    place(p, 8, 100);
    state.battle = {1, 2, 30, 1, {}};
    state.turn.current_country = 0;
    state.bounds = {0, 0, 9, 1};
    return state;
}


void damage_profiles(DamageExchangeInput in) {
    in.attacker.minimum_attack = 2;
    in.attacker.maximum_attack = 11;
    in.attacker.has_steady_skill = true;
    in.defender.strength = 19;
    for (int variant=0; variant<4; ++variant) {
        in.attacker.has_skill_31 = (variant & 1) != 0;
        in.defender.has_skill_32 = (variant & 2) != 0;
        in.attack.target_defense_reduction = variant == 3 ? .25f : 0.0f;
        const auto curve = steady_attack_profile(in);
        require(curve.has_value(), "Missing interior range");
        long long normal_sum=0, steady_sum=0;
        for (int seed=1; seed<=65536; ++seed) {
            BattleRandom a(seed), b(seed);
            const auto normal=calculate_damage(in,a), steady=calculate_damage(in,b,&*curve);
            require(normal.damage_to_attacker==steady.damage_to_attacker &&
                    normal.counterattack_rolls.values==steady.counterattack_rolls.values, "Changed counterattack");
            require(steady.steady && !steady.attacker_maximum_rolls, "Unexpected offensive critical");
            require(normal.defender_reduces_damage_to_one == steady.defender_reduces_damage_to_one, "Lost defensive proc");
            if (steady.defender_reduces_damage_to_one) require(steady.damage_to_defender==1,"Lost defense");
            else require(steady.damage_to_defender>=curve->minimum && steady.damage_to_defender<=curve->maximum,
                         "Steady roll outside displayed range");
            normal_sum+=normal.damage_to_defender;
            steady_sum+=steady.damage_to_defender;
        }
        const double ordinary=normal_sum/65536., stable=steady_sum/65536.;
        std::cout<<"variant "<<variant<<" normal "<<ordinary<<" steady "<<stable<<" range "<<curve->minimum<<".."<<curve->maximum<<"\n";
        require(std::abs(ordinary-stable)<.09,"Steady damage changed the mean");
    }
    in.attacker.has_skill_31 = in.defender.has_skill_32 = false;
    in.attack.target_defense_reduction=0;
    auto c=*steady_attack_profile(in);
    in.defender.strength=c.minimum;
    require(preferred_ai_attack(in).has_value(),"Missed reliable finishing attack");
    in.defender.strength=c.maximum+1;
    require(!preferred_ai_attack(in),"AI should gamble above the steady ceiling");
    in.ruleset=BattleRuleset::classic;
    require(!steady_attack_profile(in),"Classic unexpectedly offered steady");
}

void industrial_field_support(CombatDefinitions d) {
    auto state = battle(BattleRuleset::steady);
    auto& board = state.position;
    board.city_industry = true;
    d.construction_income[0] = {{8,2,0},{12,3,0}};
    board.player_sector = 0;
    board.geographic_sectors.assign(board.tiles.size(), 0);
    board.geographic_sectors[8] = 1;
    for (auto& tile : board.tiles) {
        tile.unit.reset();
        tile.construction.reset();
    }
    board.tiles[0].construction = ConstructionSnapshot{0,2};
    auto& nation = board.countries.at(0);
    nation.resources = {100,80,30};
    nation.sector_budgets[0] = {40,20,0};
    nation.sector_budgets[1] = {20,10,0};
    place(board,3,60);
    auto& unit = *board.tiles[3].unit;
    unit.command_sector = 0;
    settle_theater_support(board,d,0);
    require(unit.supply_cost == 3 && unit.strength == 66 && unit.industrial_replacements == 6,
            "A working city did not reinforce the resting unit at range");
    require(nation.resources.industry == 78 && sector_funds(board,0,0).industry == 18 &&
            sector_funds(board,0,1).industry == 10, "One reinforcement consumed two budgets");
    change_territory_owner(board,2,1);
    settle_theater_support(board,d,0);
    require(unit.turns_isolated == 1 && unit.strength == 66 && nation.resources.industry == 78,
            "Raider received replacements through occupied land");
    begin_unit_turn(unit,d,nation,2);
    const int first_march = unit.movement;
    settle_theater_support(board,d,0);
    begin_unit_turn(unit,d,nation,3);
    require(unit.turns_isolated == 2 && unit.movement > 0 && unit.movement < first_march,
            "Extended isolation must constrain mobility after a short raid");
    change_territory_owner(board,2,0);
    change_territory_owner(board,0,1);
    change_territory_owner(board,0,0);
    settle_theater_support(board,d,0);
    require(board.tiles[0].industry_disrupted && unit.industrial_replacements == 0 &&
            nation.resources.industry == 78, "Recapture immediately duplicated industrial support");
    board.tiles[0].industry_disrupted = false;
    settle_theater_support(board,d,0);
    require(unit.turns_isolated == 0 && unit.industrial_replacements > 0, "Restored link failed to support troops");
    require(!can_manufacture(board,0,0,OrdnanceId::gribeauval_carriage), "Obsolete stock order in industry mode");
    const auto before = nation.resources;
    allocate_theater_income(board,d,0,{},false);
    require(nation.resources == before, "National support duplicated the treasury");
}

void sea_allied_and_sector_budgets(CombatDefinitions d) {
    d.armies.push_back({14, ArmyCategory::navy, 0, 10, 10, 0, 1, 1, 125, 3});
    d.construction_income[3] = {{6,1,0},{10,2,0}};
    d.construction_supply[3] = {15, 24};
    d.cards[44] = {CardKind::special, 0, 0, 65, 0, 0};
    d.construction_maximum_level[0] = 2;
    d.construction_recruits[0] = {{}};

    // 1. Sea-lane supply reach (> 8 hexes) and hostile naval blockade.
    {
        runtime::GameState state;
        state.content_id = "sea-supply-test";
        auto& board = state.position;
        board.ruleset = BattleRuleset::steady;
        board.city_industry = true;
        board.grid = {13, 2};
        board.tiles.resize(26);
        board.player_sector = 0;
        board.geographic_sectors.assign(26, 0);
        board.countries.emplace(0, CombatCountrySnapshot{1, false, 0});
        board.countries.emplace(1, CombatCountrySnapshot{2, true, 0});
        for (auto& [id, owner] : board.countries) {
            (void)id;
            owner.survival_mode = 1;
            owner.card_cooldowns.fill(-1);
        }
        state.turn.current_country = 0;
        for (int id = 0; id < 26; ++id) {
            auto& tile = board.tiles[id];
            tile.active = true;
            tile.terrain_id = id < 13 ? 1 : 0;
            tile.movement_cost = 1;
        }
        change_territory_owner(board, 0, 0);
        board.tiles[0].construction = ConstructionSnapshot{3, 2};
        change_territory_owner(board, 10, 0);
        auto& ship = board.tiles[10].unit.emplace(CombatUnitSnapshot{2, 100, 125, 0, 0, 0, {}});
        ship.identity = allocate_unit_identity(board);
        ship.command_sector = 0;
        board.countries.at(0).resources = {50, 20, 30};
        board.countries.at(0).sector_budgets[0] = {50, 20, 0};
        state.battle = {2, 1, 30, 1};
        state.battle.command_centers = {0};
        state.bounds = {0, 0, 13, 2};

        settle_theater_support(board, d, 0);
        require(board.tiles[10].unit->supply_cost == 10 && board.tiles[10].unit->turns_isolated == 0 &&
                board.tiles[10].unit->industrial_replacements == 6,
                "Sea lane within 16 hexes failed to sustain and reinforce ship");
        persistence::validate_game_state(state, d);

        for (int blocker : {15, 19}) {
            board.tiles[blocker].terrain_id = 1;
            change_territory_owner(board, blocker, 1);
            auto& raider = board.tiles[blocker].unit.emplace(CombatUnitSnapshot{2, 100, 125, 0, 0, 0, {}});
            raider.identity = allocate_unit_identity(board);
        }
        settle_theater_support(board, d, 0);
        require(board.tiles[10].unit->supply_cost == -1 && board.tiles[10].unit->turns_isolated == 1 &&
                board.tiles[10].unit->industrial_replacements == 0,
                "Hostile naval screening failed to sever extended sea lane");
    }

    // 2. Allied port relay preserves link without draining allied or own industry.
    {
        auto state = battle(BattleRuleset::steady);
        auto& board = state.position;
        board.city_industry = true;
        board.player_sector = 0;
        board.geographic_sectors.assign(board.tiles.size(), 0);
        for (auto& tile : board.tiles) {
            tile.unit.reset();
            tile.construction.reset();
        }
        board.countries.at(1).relationship_group = 1;
        board.tiles[0].terrain_id = 1;
        change_territory_owner(board, 0, 1);
        board.tiles[0].construction = ConstructionSnapshot{3, 2};
        change_territory_owner(board, 1, 0);
        change_territory_owner(board, 2, 0);
        place(board, 2, 60);
        board.tiles[2].unit->command_sector = 0;
        board.countries.at(0).resources = {50, 80, 30};
        board.countries.at(0).sector_budgets[0] = {50, 20, 0};
        board.countries.at(1).resources = {50, 50, 30};

        settle_theater_support(board, d, 0);
        const auto& u = *board.tiles[2].unit;
        require(u.supply_cost == 3 && u.turns_isolated == 0 && u.industrial_replacements == 0 &&
                board.countries.at(0).resources.industry == 80 && board.countries.at(1).resources.industry == 50,
                "Allied port relay must keep link alive without taking industrial replacements");
    }

    // A port is a crossing, not just a possible foreign supply source.
    // Vary the permissions on a single route and keep the landing out of local supply.
    if constexpr (CandidateDecision::built) {
        auto board = battle(BattleRuleset::steady).position;
        board.city_industry = board.dynamic_battlefield = true;
        board.player_sector = 0;
        board.geographic_sectors.assign(board.tiles.size(), 0);
        for (auto& tile : board.tiles) tile.unit.reset();
        board.tiles[0].terrain_id = 1;
        board.tiles[0].construction = ConstructionSnapshot{3, 2};
        board.tiles[0].construction->durability = 36;
        board.tiles[1].construction = ConstructionSnapshot{0, 1};
        board.tiles[1].construction->durability = 13;
        place(board, 2, 60);
        board.tiles[2].unit->command_sector = 0;
        board.countries.at(0).resources = {50, 80, 30};
        board.countries.at(0).sector_budgets[0] = {50, 20, 0};
        const auto check_port = [&](CombatSnapshot snapshot, int cost, int spent, const char* message) {
            settle_theater_support(snapshot, d, 0);
            const auto& unit = *snapshot.tiles[2].unit;
            const auto& side = snapshot.countries.at(0);
            require(unit.supply_cost == cost && unit.turns_isolated == (cost < 0 ? 1 : 0) &&
                    unit.industrial_replacements == 3 * spent && side.resources.industry == 80 - spent &&
                    side.sector_budgets.at(0).industry == 20 - spent, message);
        };
        check_port(board, 2, 1, "Own port without diplomacy");
        board.diplomacy[{0,1}].status = DiplomaticStatus::war;
        check_port(board, 2, 1, "Diplomacy must not remove access to own dock");
        auto closed = board;
        closed.tiles[0].sea_blocked_edges = 63;
        check_port(closed, -1, 0, "Closed edge bypassed");
        closed = board;
        closed.tiles[0].construction->durability = 29;
        check_port(closed, -1, 0, "Ruined port provided supply");
        closed = board;
        closed.tiles[0].construction.reset();
        check_port(closed, -1, 0, "Missing pier provided supply");
        closed = board;
        closed.tiles[0].construction->durability = 30;
        check_port(closed, 2, 1, "Operational threshold blocked");
        closed.tiles[0].fire = 1;
        check_port(closed, -1, 0, "Burning pier provided supply");
        closed = board;
        closed.tiles[0].industry_disrupted = true;
        check_port(closed, -1, 0, "Disrupted pier provided supply");
        change_territory_owner(board, 0, 1);
        board.tiles[0].industry_disrupted = false;
        check_port(board, -1, 0, "Hostile pier provided supply");
        board.diplomacy.at({0,1}).status = DiplomaticStatus::neutral;
        check_port(board, -1, 0, "Neutral pier provided supply");
        for (const auto status : {DiplomaticStatus::allied, DiplomaticStatus::military_access}) {
            board.diplomacy.at({0,1}).status = status;
            check_port(board, 3, 0, "Transit lost or foreign workshop billed");
        }
    }

    // 3. Sector budget guard in ai_production_plan::upgrade().
    {
        auto state = battle(BattleRuleset::steady);
        auto& board = state.position;
        board.city_industry = true;
        board.player_sector = 0;
        board.geographic_sectors.assign(board.tiles.size(), 0);
        board.geographic_sectors[0] = 1;
        for (auto& tile : board.tiles) {
            tile.unit.reset();
            tile.construction.reset();
        }
        board.tiles[0].construction = ConstructionSnapshot{0, 1};
        board.countries.at(0).resources = {200, 100, 100};
        board.countries.at(0).sector_budgets[0] = {100, 50, 0};
        board.countries.at(0).sector_budgets[1] = {10, 0, 0};

        AiProductionAvailability avail{};
        avail.recruitment.fill(-1);
        avail.installations.fill(-1);
        for (std::uint32_t seed = 1; seed <= 32; ++seed) {
            PlatformRandom rng(seed);
            const auto plan = plan_ai_production_category(
                board, d, 0, state.bounds, avail, AiProductionCategory::upgrade, rng);
            require(!plan.has_value(), "AI planned city upgrade in an underfunded sector");
        }

        board.tiles[1].construction = ConstructionSnapshot{0, 1};
        bool picked_funded_sector = false;
        for (std::uint32_t seed = 1; seed <= 64; ++seed) {
            PlatformRandom rng(seed);
            const auto plan = plan_ai_production_category(
                board, d, 0, state.bounds, avail, AiProductionCategory::upgrade, rng);
            if (plan) {
                require(plan->intermediate == 1, "AI upgraded city in sector 1 despite insufficient budget");
                picked_funded_sector = true;
            }
        }
        require(picked_funded_sector, "AI failed to upgrade city in funded sector 0");
    }
}

void scheduled_attack(CombatDefinitions d) {
    auto state=battle(BattleRuleset::steady);
    auto& position=state.position;
    position.countries.at(0).ai_controlled=true;
    d.armies[0].minimum_attack=1;
    d.commanders[12]={{13,-1,-1,-1}};
    position.tiles[3].unit->commander=CommanderSnapshot{12,{},1,{-1,-1}};
    position.tiles[4].unit->strength=14;
    const auto& unit=*position.tiles[3].unit;
    state.ai.followup=AiFollowup{AiCommandKind::attack,-1,3,4,unit.identity};
    const auto tick=advance_ai_tick(position,d,state.battle,state.turn,state.headquarters,state.ai,
                                    state.bounds,state.battle_random,state.platform_random,false,AiPolicy::enhanced);
    require(tick.status==AiTickStatus::submitted && state.ai.submitted->kind==AiCommandKind::steady_attack,
            "Enhanced AI submitted a normal follow-up against a wounded defender");
    const auto result=settle_ai_command(position,d,state.battle,state.turn,state.headquarters,state.ai,
                                        state.battle_random,state.platform_random);
    const auto& attack=std::get<AttackResult>(result.action);
    require(attack.status==AttackStatus::applied && attack.main_damage.steady && !position.tiles[4].unit,
            "AI queued a reliable finish but the executor used a different attack");
}

void eligibility_and_turns(CombatDefinitions d) {
    auto state=battle(BattleRuleset::steady);
    auto& p=state.position;
    d.armies[0].minimum_attack=1;
    d.commanders[12]={{13,-1,-1,-1}};
    d.commanders[13]={{11,-1,-1,-1}};
    d.commanders[14]={{7,-1,-1,-1}};
    auto& u=*p.tiles[3].unit;
    for(int cat=0;cat<3;++cat) {
        d.armies[0].category=static_cast<ArmyCategory>(cat);
        u.commander=CommanderSnapshot{12+cat,{},1,{-1,-1}};
        require(steady_attack_profile(resolve_damage_exchange(p,d,3,4)).has_value(),"Matching active branch skill missing");
        u.commander->active_skill_count=0;
        require(!steady_attack_profile(resolve_damage_exchange(p,d,3,4)),"Locked skill granted steady");
        u.commander=CommanderSnapshot{12+(cat+1)%3,{},1,{-1,-1}};
        require(!steady_attack_profile(resolve_damage_exchange(p,d,3,4)),"Wrong branch granted steady");
    }
    d.armies[0].category=ArmyCategory::infantry;
    u.commander.reset();
    const auto before=state;
    require(execute_attack(p,d,{0,3,4,false,true},state.battle,state.headquarters,state.battle_random,state.platform_random).status
            !=AttackStatus::applied && state==before,"Invalid steady order changed the board");
    u.strength=40;
    p.tiles[2].construction=ConstructionSnapshot{0,1};
    const auto rested=p;
    BattleRandom turns(7);
    finish_tile_turn(p,d,3,turns);
    require(p.tiles[3].unit->strength==40,"City healed adjacent regiment");
    p=rested;
    place(p,2,100);
    d.items[3].function=13;
    d.items[3].value=2;
    p.tiles[2].unit->commander=CommanderSnapshot{12,{},1,{3,-1}};
    finish_tile_turn(p,d,3,turns);
    require(p.tiles[3].unit->strength==42,"Allied flag did not heal adjacent regiment");
    p=rested;
    p.tiles[3].construction=ConstructionSnapshot{0,2};
    finish_tile_turn(p,d,3,turns);
    require(p.tiles[3].unit->strength==64,"Original city recovery lost");
}

void isolated_movement_one_strategy(CombatDefinitions d) {
    auto state = battle(BattleRuleset::steady);
    auto& p = state.position;
    p.tiles[4].unit.reset();
    p.tiles[3].unit->movement = 1;

    p.city_industry = true;
    const auto theater_candidates = query_ai_strategic_candidates(
        p, d, 0, 3, state.bounds, AiStrategyContext{0, 0, 0, true}, state.platform_random);
    require(!theater_candidates.empty(),
            "City-industry mode should allow strategic movement planning for isolated units with movement == 1");

    p.city_industry = false;
    bool threw = false;
    try {
        (void)query_ai_strategic_candidates(
            p, d, 0, 3, state.bounds, AiStrategyContext{0, 0, 0, false}, state.platform_random);
    } catch (const std::domain_error& err) {
        threw = std::string(err.what()).find("divides by zero for movement below two") != std::string::npos;
    }
    require(threw, "Classic mode must preserve original movement < 2 domain_error check");
}

void step_aside_recruitment(CombatDefinitions d) {
    auto g = battle(BattleRuleset::steady);
    auto& p = g.position;
    p.city_industry = true;
    p.geographic_sectors.assign(p.tiles.size(), 0);
    g.battle.command_centers = {0, 8};
    auto& n = p.countries.at(0);
    n.ai_controlled = true;
    n.army_country_name = "others";
    n.resources = {200, 100, 500};
    n.sector_budgets[0] = {200, 100, 0};
    n.army_technology[0] = 0;
    d.army_sets["others"][{0, 0}] = ArmyProfile{0};
    d.cards[0] = CardDefinition{CardKind::recruit, 0, 0, 60, 0, 0};
    d.construction_recruits[0] = {{{0, 0}}};
    d.construction_income[0] = {{20, 10, 40}};
    d.construction_maximum_level[0] = 6;
    for (auto& x : p.tiles) x.unit.reset();
    p.tiles[0].construction = ConstructionSnapshot{0, 1};
    place(p, 0, 50);
    p.tiles[0].unit->command_sector = 0;
    const auto id = p.tiles[0].unit->identity;
    const CandidateDecision scope(0, true);
    const auto probe = [&](const CombatSnapshot& b, int seed, bool see_exit = true) {
        PlatformRandom random(seed);
        std::vector<std::uint8_t> visible(b.tiles.size(), 1);
        if (!see_exit) visible[1] = 0;
        return plan_ai_production_category(b, d, 0, g.bounds, {}, AiProductionCategory::land, random, visible);
    };
    auto empty = p;
    empty.tiles[0].unit.reset();
    require(can_play_card(empty, d, 0, 0, 0) && !can_play_card(p, d, 0, 0, 0), "Only the empty city may recruit");
    auto broke = p;
    broke.countries.at(0).sector_budgets[0].money = 0;
    auto blocked = p;
    blocked.tiles[1].fire = 1;
    auto unknown = p;
    unknown.tiles[0].unit->behavior = 77;
    auto guest = p;
    set_guest_country(guest, 0, 1);
    auto& trial = d.ai_ablation.operator_trial;
    trial.seat = 0;
    for (int seed = 1; seed <= 32; ++seed) require(!probe(p, seed), "Default must retain the production baseline");
    trial.step_aside_recruitment = true;
    if constexpr (!CandidateDecision::built) {
        for (int seed = 1; seed <= 32; ++seed)
            require(!probe(p, seed), "A trial flag enabled a candidate in the baseline build");
        return;
    }
    bool offered = false;
    for (int seed = 1; seed <= 32; ++seed) {
        require(!probe(unknown, seed), "An unknown behavior must not release the garrison");
        require(!probe(broke, seed) && !probe(blocked, seed) && !probe(guest, seed) && !probe(p, seed, false),
                "No departure with an unfunded site, blocked exit, guest or unseen destination");
        if (auto plan = probe(p, seed)) {
            require(plan->kind == AiPlanKind::move_card && plan->source == 0 && plan->intermediate == 1 &&
                    plan->destination == 0 && plan->card == 0, "Recruitment requires a legal departure and return to the site");
            offered = true;
        }
    }
    require(offered, "Vacant-after-departure city was rejected before the move");
    require(p.tiles[0].unit->identity == id && !p.tiles[1].unit && n.resources.money == 200,
            "Planning changed occupancy or paid in advance");
    // Force no strategy or result. Look for a seed where the ordinary
    // production scheduler selects this branch before unit fallback.
    for (int card = 37; card <= 46; ++card) d.cards[card] = CardDefinition{CardKind::special, 0, 0, 999, 0, 0};
    p.geographic_sectors[1] = 1;
    d.cards[17] = CardDefinition{CardKind::recruit, 6, 0, 999, 0, 0};
    n.army_technology[6] = -1;
    n.reforms.fill(maximum_reform_level); // Do not confound the two budgets with an earlier reform purchase.
    n.resources = {700, 250, 500};
    n.sector_budgets[1] = {500, 150, 0};
    n.front.reviewed_round = g.battle.round;
    const auto offer = [&](const CombatSnapshot& board, int seed) {
        PlatformRandom random(seed);
        auto plan = plan_ai_action(board, d, g.battle, 0, g.bounds, random, AiPolicy::enhanced);
        return plan && plan->kind == AiPlanKind::move_card && plan->card == 0;
    };
    for (bool delegated : {false, true}) {
        auto h = g;
        auto& board = h.position;
        board.countries.at(0).ai_controlled = !delegated;
        board.delegated_turn = delegated;
        board.player_sector = delegated ? 2 : -1;
        int seed = 1;
        while (seed <= 32 && !offer(board, seed)) ++seed;
        require(seed <= 32, "The real scheduler never offered a legal step-aside");
        if (!delegated) {
            auto regroup = board;
            auto& owner = regroup.countries.at(0);
            owner.front.mission = FrontMission::regroup;
            owner.front.target = 2;
            require(!offer(regroup, seed), "A rich adjacent sector bypassed the home regroup guard");
            std::swap(owner.sector_budgets[0], owner.sector_budgets[1]);
            require(offer(regroup, seed), "An adjacent sector blocked a funded home regroup");
        }
        h.platform_random = PlatformRandom(seed);
        const auto submit = [&] {
            return advance_ai_tick(board, d, h.battle, h.turn, h.headquarters, h.ai, h.bounds,
                                   h.battle_random, h.platform_random, false, AiPolicy::enhanced);
        };
        const auto settle = [&] {
            return settle_ai_command(board, d, h.battle, h.turn, h.headquarters, h.ai, h.battle_random,
                                     h.platform_random, AiPolicy::enhanced);
        };
        require(submit().status == AiTickStatus::submitted && h.ai.submitted->kind == AiCommandKind::move &&
                h.ai.followup && h.ai.followup->target == 0, "The move needs a pending purchase at the city");
        require(std::get<MovementResult>(settle().action).status == MovementStatus::applied &&
                !board.tiles[0].unit && board.countries.at(0).resources.money == 700, "Departure cannot prepay");
        auto stale = h;
        auto& treasury = stale.position.countries.at(0);
        treasury.sector_budgets.at(0).money = 0;
        treasury.sector_budgets.at(1).money = 700;
        const auto retry = advance_ai_tick(stale.position, d, stale.battle, stale.turn, stale.headquarters, stale.ai,
                                           stale.bounds, stale.battle_random, stale.platform_random, false, AiPolicy::enhanced);
        require((retry.status != AiTickStatus::submitted || stale.ai.submitted->kind != AiCommandKind::card ||
                 stale.ai.submitted->card != 0) && !stale.position.tiles[0].unit &&
                stale.position.countries.at(0).resources.money == 700, "The city lost funding after departure");
        require(submit().status == AiTickStatus::submitted && h.ai.submitted->kind == AiCommandKind::card &&
                h.ai.submitted->target == 0, "The queued card must return to the city");
        require(std::get<CardPurchaseResult>(settle().action).purchased && board.tiles[1].unit &&
                board.tiles[1].unit->identity == id &&
                board.tiles[0].unit && board.tiles[0].unit->identity != id && !h.ai.followup &&
                board.countries.at(0).resources.money == 640 && board.countries.at(0).sector_budgets.at(0).money == 140 &&
                board.countries.at(0).sector_budgets.at(1).money == 500, "Post-move recruitment pays exactly once");
    }
}

void fort_only_recovery_and_cityless_fort_guard(CombatDefinitions d) {
    // Add a fort army definition (index 2, type 21, ArmyCategory::fort) and a recruit card 0.
    d.armies.push_back({21, ArmyCategory::fort, 0, 10, 10, 0, 1, 2, 100, 0});
    d.army_sets["others"][{0, 0}] = ArmyProfile{0};
    d.army_sets["others"][{21, 0}] = ArmyProfile{2};
    d.cards[0] = CardDefinition{CardKind::recruit, 0, 0, 60, 0, 0};
    d.construction_recruits[0] = {{{0, 0}}};
    d.construction_income[0] = {{20, 10, 10}};
    d.construction_maximum_level[0] = 6;

    auto state = battle(BattleRuleset::steady);
    auto& p = state.position;
    p.city_industry = true;
    p.geographic_sectors.assign(p.tiles.size(), 0);
    state.battle.game_mode = 2;
    state.battle.command_centers = {1, 7};
    p.countries.at(0).ai_controlled = true;
    p.countries.at(0).army_country_name = "others";
    p.countries.at(0).resources = {200, 100, 200};
    p.countries.at(0).sector_budgets[0] = {200, 100, 0};
    for (int id = 0; id < 9; ++id) p.tiles[id].unit.reset();
    p.tiles[0].construction = ConstructionSnapshot{0, 1};
    // Place only a stationary fort on tile 2: recover_field_army must still recruit a mobile unit at tile 0.
    p.tiles[2].unit = CombatUnitSnapshot{2, 100, 100, 0, 0, 0, {}};
    p.tiles[2].unit->identity = allocate_unit_identity(p);
    const auto recovery = recover_field_army(p, d, state.battle, 0, state.bounds);
    require(recovery.has_value() && recovery->kind == AiPlanKind::card && recovery->card == 0 &&
            recovery->intermediate == 0,
            "Stationary fort blocked recover_field_army from recruiting a mobile formation");
}
}
int main() {
    try {
        const auto d=definitions();
        const auto state=battle(BattleRuleset::steady);
        damage_profiles(resolve_damage_exchange(state.position,d,3,4));
        eligibility_and_turns(d);
        scheduled_attack(d);
        industrial_field_support(d);
        sea_allied_and_sector_budgets(d);
        isolated_movement_one_strategy(d);
        fort_only_recovery_and_cityless_fort_guard(d);
        step_aside_recruitment(d);
    } catch(const std::exception& ex) { std::cerr<<ex.what()<<'\n'; return 1; }
}
