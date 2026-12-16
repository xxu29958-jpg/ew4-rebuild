#pragma once
#include "echo253.hpp"
#include "rules/decision_observer.hpp"
#include "rules/ai_oep_tactics.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_commitment.hpp"
#include "rules/ai_allegiance.hpp"
#include <iostream>
#include <string>
#include <stdexcept>

// Host only. All callbacks are read-only and confined to the recorded play.
// None of the accounting is available to a policy.
namespace readback254 {
using namespace ew4::rules;
using audit253::tick;
inline int arm=0,peer=0;
inline bool live=false;
inline auto id(const CombatSnapshot& b,int tile) -> std::uint64_t {
    if (tile<0 || tile>=b.grid.tile_count() || !b.tiles[tile].unit) return 0;
    return b.tiles[tile].unit->identity;
}
inline void report(const char* key,int country,const TheaterDirective& v) {
    std::cout<<key<<' '<<tick<<' '<<country<<' '<<v.sector<<' '<<int(v.mission)<<' '<<v.target<<' '
             <<v.priority<<' '<<v.budget_floor.money<<' '<<v.budget_floor.industry<<' '<<v.budget_floor.food<<' '
             <<v.committed_round<<' '<<v.reviewed_round<<' '<<v.lead_commander_id;
    for(auto u:v.assigned_reserves)std::cout<<' '<<u;
    for(const auto& [u,d]:v.reserve_departures)std::cout<<" d"<<u<<'@'<<d;
    std::cout<<'\n';
}
struct Watch final: DecisionObserver {
    int fronts=0,near=0,routine=0,candidates=0,conditional=0;
    void front_candidate(const CombatSnapshot&,int,const FrontOrder&,const TheaterBeliefState*,
                         std::span<const std::uint8_t>,FrontMission,int,int,int,int,int,bool in_range) override {
        ++fronts;near+=in_range;
    }
    void national_review(const JointDecisionTrace& t,const CombatSnapshot& b) override {
        if(t.nodes_evaluated<0 || t.nodes_evaluated>96)throw std::runtime_error("Review budget");
        std::cout << "R " << tick << ' ' << t.round << ' ' << t.country << ' ' << t.info_set_hash
                  << ' ' << t.nodes_evaluated << ' ' << t.candidates.size() << ' ' << t.chosen_candidate_id << '\n';
        for (const auto& c:t.candidates) {
            std::cout<<"A "<<tick<<' '<<c.id<<' '<<c.feasible<<' '<<c.nodes_evaluated<<' '<<c.root_visits<<' '
                     <<c.search_horizon<<' '<<c.allocator_stage_reached<<' '<<c.base_score<<' '<<c.expected_belief_score
                     <<' '<<c.worst_belief_score<<' '<<c.switch_penalty<<' '<<c.total_score<<' '<<c.risk_support<<'\n';
        }
        for(const auto& s:t.summaries){
            for(int i=0;i<s.subfront_count;++i) {
                const auto& f=s.subfronts.at(i);
                std::cout<<"S "<<tick<<' '<<s.sector<<' '<<i<<' '<<s.primary_subfront<<' '<<s.player_owned
                         <<' '<<s.target_tile<<' '<<f.target_tile<<' '<<f.key_city_tile<<' '<<f.own_strength
                         <<' '<<f.enemy_strength<<' '<<f.observed_enemy_strength<<' '<<f.supply_health<<'\n';
            }
        }
        for(const auto& [_,d]:b.countries.at(t.country).theater_directives)report("B",t.country,d);
        if(const auto* c=t.chosen()) {
            for(const auto& d:c->directives)report("D",t.country,d);
            const auto& p=c->anticipated_counter;
            std::cout<<"F "<<tick<<' '<<c->projected_cities_held_delta<<' '<<c->projected_supply_delta<<' '
                     <<p.actor_unit_id<<' '<<p.from_tile<<' '<<p.to_tile<<' '<<p.eta_rounds
                     <<' '<<c->counter_unit_id<<' '<<c->counter_from_tile<<' '<<c->counter_to_tile<<' '
                     <<c->counter_eta_rounds<<" p"<<p.kind<<" c"<<c->counteraction_kind<<'\n';
        }
    }
    void operator_event(int country,std::string_view key,std::int64_t v) override {
        std::cout<<"K "<<tick<<' '<<country<<' '<<key<<' '<<v<<'\n';
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override { ++routine; }
    void oep_candidate(int,int,bool,bool c) override {++candidates;conditional+=c;}
    void oep_decision(const OepDecisionTelemetry& t) override {
        std::cout<<"T "<<tick<<' '<<t.country<<' '<<t.anchor_tile<<' '<<t.anchor_unit_id<<' '<<t.sector<<' '
                 <<t.directive_target<<' '<<int(t.directive_mission)<<' '<<t.objective_in_cluster<<' '
                 <<t.anchor_is_assigned_reserve<<' '<<t.outcome<<' '<<t.tier<<' '<<t.chosen_unit_tile<<' '
                 <<t.chosen_unit_id<<' '<<t.non_wait_actions<<' '<<t.mission_weight<<'\n';
    }
    void opportunity(const CombatSnapshot& b,const CombatDefinitions&,int seat,
                     const PlanObservation& obs,const std::optional<AiPlan>& action) override {
        const auto f=obs.order.value_or(FrontOrder{});
        const auto p=action.value_or(AiPlan{});
        std::cout<<"P "<<tick<<' '<<seat<<' '<<obs.planner_owner<<' '<<obs.source<<' '<<obs.anchor<<' '<<id(b,obs.anchor)
                 <<' '<<obs.sector_directive<<' '<<f.sector<<' '<<int(f.mission)<<' '<<f.target<<' '
                 <<f.issued_round<<' '<<f.reviewed_round<<' '<<bool(action)<<' '<<p.source<<' '<<id(b,p.source)
                 <<' '<<int(p.kind)<<' '<<p.intermediate<<' '<<p.destination<<' '<<p.card<<' '<<fronts<<' '<<near
                 <<' '<<routine<<' '<<candidates<<' '<<conditional<<'\n';
        fronts=near=routine=candidates=conditional=0;
    }
    void before_action(const CombatSnapshot&,int,std::string_view,int,int) override {}
    void after_action(const CombatSnapshot&,bool,const AttackResult*) override {}
};
inline Watch observer;

// OEP records one line per call, including calls with no assignment.
struct End {
    OepClusterDiagnostics& t;
    int country;
    ~End() {
        if (!live) return;
        std::cout<<"O "<<tick<<' '<<country<<' '<<t.ran_oep<<' '<<t.bypassed_as_routine<<' '<<t.anchor_tile<<' '
                 <<t.pivotal_units<<' '<<t.active_units<<' '<<t.routine_units<<' '<<t.cluster_friendly_count<<' '
                 <<t.cluster_enemy_count<<' '<<t.cluster_tile_count<<' '<<t.total_ply1_evals<<' '<<t.ply1_replays<<' '
                 <<t.reused_ply1<<' '<<t.reused_horizons<<' '<<t.total_ply2_evals<<' '<<t.total_ply3_evals<<' '
                 <<t.baseline_score<<' '<<t.best_ply1_score<<' '<<t.best_ply2_delta<<' '<<t.best_ply3_gain<<' '
                 <<t.best_total_score<<' '<<t.earlier_rank<<' '<<t.finalist_rank<<' '<<t.selected_rank<<' '
                 <<t.chosen_lead_tile<<' '<<t.chosen_action_count<<' '<<t.deferred_evals<<'\n';
    }
};
template<class Context,class Genome>
void sequence(const Context& ctx,const Genome& g,int n,int country,const CombatSnapshot& b) {
    if(!live)return;
    const auto world = [&](int i){return i<0?-1:ctx.initial_state.tiles.at(i).world_tile;};
    for(int j=0;j<n;++j){
        const auto k=g.order.at(j);
        const auto& a=ctx.actions.at(k).at(g.action_idx.at(k));
        const auto src=world(ctx.initial_state.friendlies.at(k).tile_idx);
        std::cout<<"G "<<tick<<' '<<country<<' '<<j<<' '<<int(k)<<' '<<src<<' '<<id(b,src)
                 <<' '<<int(a.kind)<<' '<<world(a.landing_idx)<<' '<<world(a.target_idx)
                 <<' '<<a.requires_vacant_landing<<' '<<a.is_objective_capture<<' '<<int(ctx.action_counts.at(k))<<'\n';
    }
}
}
