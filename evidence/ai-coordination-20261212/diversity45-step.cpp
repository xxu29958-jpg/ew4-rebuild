// Observe the production decision on a decoded copy of each checkpoint.
// Arguments: asset directory and one or more saves directly before a decision.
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
}
int main(int argc,char** argv) try {
    require(argc>2,"assets checkpoint ...");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    for (int i=2; i<argc; ++i) {
        const auto file=fs::path(argv[i]);
        const auto raw=tools::read_file(file);
        const auto source=persistence::decode_game_save(raw,id,defs);
        auto g=source.state;
        require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.ai.followup,"Not a decision");
        std::cerr<<"CUT\t"<<file.stem().string()<<"\n";
        Watch w;
        decision_observer=&w;
        auto r=runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
        decision_observer=nullptr;
        require(w.count==1 && r.plan.has_value(),"Missing decision");
        std::cout<<file.stem().string()<<"\t"<<w.unit<<'\t'<<w.anchor<<'\t'<<w.target<<'\t'<<w.t.outcome
                 <<'\t'<<r.plan->source<<'\t'<<r.plan->intermediate<<'\t'<<r.plan->destination<<'\t'<<int(r.plan->kind)
                 <<'\t'<<w.t.best_total_score<<'\n';
    }
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
