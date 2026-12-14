// Inspect one decision and, on a separate copy, an explicitly named alternative.
// Emit the actual portfolio for the chosen unit, including conditional actions.
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/movement_action.hpp"
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_execution.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_production.hpp"
#include "rules/country_turn.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include "runtime/battle_messages.hpp"
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>


namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}
struct Watch final : DecisionObserver {
    int reviewed = 0, nodes = 0, anchor = -1, target = -1, sector = -1, mission = -1;
    int before = -1, after = -1, legal = 0, attackable = 0, threat = 0, guard = 0, step_closer = 0;
    int role = 0, reserve = 0, hp = 0, max_hp = 0, isolated = 0, owner = -1;
    std::string via = "-", planner = "-", oep = "-";
    std::uint64_t unit = 0;
    void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                         std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
    void national_review(const JointDecisionTrace& trace,const CombatSnapshot&) override {
        ++reviewed;
        nodes = trace.nodes_evaluated;
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    OepDecisionTelemetry t;
    std::string offers;
    int count = 0;
    void oep_decision(const OepDecisionTelemetry& d) override { t=d; ++count; }
    void oep_candidate(int land, int attack, bool wait, bool conditional) override {
        if (!offers.empty()) offers+="|";
        offers+=std::to_string(land)+","+std::to_string(attack)+","+
                std::to_string(wait)+","+std::to_string(conditional);
    }
    void opportunity(const CombatSnapshot& b,const CombatDefinitions& defs,int seat,const PlanObservation& obs,
                     const std::optional<AiPlan>& action) override {
        via = obs.source;
        planner = obs.planner_owner;
        anchor = obs.anchor;
        if (!action || action->source < 0 || !b.tiles.at(action->source).unit) return;
        const int from = action->source;
        const auto& actor = *b.tiles.at(from).unit;
        unit = actor.identity;
        hp = actor.strength;
        max_hp = actor.maximum_strength;
        isolated = actor.turns_isolated;
        owner = b.tiles.at(from).country.value_or(-1);
        if (obs.order) {
            target = obs.order->target;
            mission = static_cast<int>(obs.order->mission);
            sector = obs.order->sector;
            reserve = actor.identity == obs.order->reserve_unit;
        }
        for (const auto& [sector_id,d] : b.countries.at(seat).theater_directives) {
            (void)sector_id;
            if (std::ranges::find(d.assigned_reserves,unit) != d.assigned_reserves.end()) ++role;
        }
        if (target >= 0) {
            before = b.grid.distance(from,target);
            after = action->intermediate >= 0 ? b.grid.distance(action->intermediate,target) : -1;
        }
        if (from != anchor || actor.movement <= 0) return;
        const auto vis = compute_theater_visibility(b,defs,seat);
        const auto movement = query_movement(b,defs,from,{seat,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
        for (int t : movement.destinations) {
            if (t == from || b.tiles.at(t).unit) continue;
            ++legal;
            if (target >= 0 && b.grid.distance(t,target)<before) ++step_closer;
        }
        if (target >= 0) threat = threatened_objective(b,defs,seat,target,true,vis);
        guard = reserve_ai_garrison(b,defs,from,true,vis);
    }
    void before_action(const CombatSnapshot&,int,std::string_view,int,int) override {}
    void after_action(const CombatSnapshot&,bool,const AttackResult*) override {}
};


void inspect(const CombatDefinitions& defs, const std::string& content, const fs::path& input,
             int source, int landing, int target) {
    const auto bytes=tools::read_file(input);
    const auto original=persistence::decode_game_save(bytes,content,defs);
    auto g=original.state;
    const int seat=g.turn.current_country;
    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.ai.followup && !g.battle.player_won &&
            computer_turn(g.position,seat) && candidate_theater_policy(g.position,g.battle,AiPolicy::enhanced),
            "Expected a free 1805 computer decision");
    Watch w;
    decision_observer=&w;
    auto result=runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
    decision_observer=nullptr;
    require(w.count==1 && result.plan && result.plan->source==source, "Expected OEP leading unit");
    const auto& plan=*result.plan;
    const auto& t=w.t;
    auto alt=original.state;
    auto& b=alt.position;
    require(b.tiles.at(source).unit && b.tiles.at(source).unit->identity==w.unit &&
            b.tiles.at(source).force_country()==seat && w.unit==t.chosen_unit_id,"Actor mismatch");
    const auto vis=compute_theater_visibility(b,defs,seat);
    bool moved=false, available=false, applied=false;
    int own=-1,other=-1;
    std::uint64_t opponent=0;
    if (source!=landing) {
        const auto m=query_movement(b,defs,source,{seat,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
        if (std::ranges::find(m.destinations,landing)!=m.destinations.end()) {
            const auto r=execute_movement(b,defs,seat,source,landing,alt.battle,
                            alt.battle_random,alt.platform_random,false,&alt.headquarters,vis);
            moved=r.status==MovementStatus::applied && b.tiles.at(landing).unit &&
                  b.tiles.at(landing).unit->identity==w.unit && b.tiles.at(landing).force_country()==seat;
        }
    }
    if (moved || landing==source) {
        const auto after=compute_theater_visibility(b,defs,seat);
        const auto attacks=attack_targets(b,defs,landing,after);
        available=std::ranges::find(attacks,target)!=attacks.end();
        if (available && b.tiles.at(target).unit) {
            opponent=b.tiles.at(target).unit->identity;
            const int hp0=b.tiles.at(landing).unit->strength, hp1=b.tiles.at(target).unit->strength;
            const auto r=execute_attack(b,defs,{seat,landing,target,false,false},alt.battle,alt.headquarters,
                                        alt.battle_random,alt.platform_random);
            applied=r.status==AttackStatus::applied;
            if (applied && r.damage_steps.size()>=2) {
                own=std::min(r.damage_steps[0].damage,hp0);
                other=std::min(r.damage_steps[1].damage,hp1);
            }
        }
    }
    require(persistence::encode_game_save(original.state,original.generation,defs,original.viewport)==bytes,
            "Changed source");
    std::cout<<"cut\tseat\tunit\tsrc\tstep\tdst\tkind\tanchor\tanchor_unit\tfront\tin_cluster\tfriendlies"
               "\tenemies\ttier\toutcome\tactive\tbaseline\tply1\tply2\ttotal\tpossible\tcloser"
               "\ttrial_land\ttrial_target\ttrial_move\ttrial_available\ttrial_attack\ttrial_enemy"
               "\ttrial_self_loss\ttrial_other_loss\tportfolio\n"
             <<input.stem().string()<<'\t'<<seat<<'\t'<<w.unit<<'\t'<<plan.source<<'\t'<<plan.intermediate
             <<'\t'<<plan.destination<<'\t'<<int(plan.kind)<<'\t'<<t.anchor_tile<<'\t'<<t.anchor_unit_id
             <<'\t'<<t.directive_target<<'\t'<<t.objective_in_cluster<<'\t'<<t.cluster_friendlies
             <<'\t'<<t.cluster_enemies<<'\t'<<t.tier<<'\t'<<t.outcome<<'\t'<<t.non_wait_actions
             <<'\t'<<t.baseline_score<<'\t'<<t.best_ply1_score<<'\t'<<t.best_ply2_delta<<'\t'<<t.best_total_score
             <<'\t'<<(w.anchor==plan.source ? w.legal : -1)<<'\t'<<(w.anchor==plan.source ? w.step_closer : -1)
             <<'\t'<<landing<<'\t'<<target<<'\t'<<(source==landing ? -1 : int(moved))
             <<'\t'<<available<<'\t'<<applied<<'\t'<<opponent<<'\t'<<own<<'\t'<<other<<'\t'<<w.offers<<'\n';
}
}
int main(int argc,char** argv) try {
    require(argc==6,"assets checkpoint source landing attack");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    inspect(defs,read_text(assets/"content-id.txt"),argv[2],std::stoi(argv[3]),std::stoi(argv[4]),std::stoi(argv[5]));
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
