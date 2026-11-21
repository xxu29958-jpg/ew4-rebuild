#include "persistence/game_save.hpp"
#include "runtime/new_game.hpp"
#include "rules/attack_action.hpp"
#include "rules/country_turn.hpp"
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
}
int main() {
    try {
        const auto d=definitions();
        const auto state=battle(BattleRuleset::steady);
        damage_profiles(resolve_damage_exchange(state.position,d,3,4));
        eligibility_and_turns(d);
        scheduled_attack(d);
    } catch(const std::exception& ex) { std::cerr<<ex.what()<<'\n'; return 1; }
}
