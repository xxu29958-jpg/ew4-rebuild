// Read-only conditional calls. Only the four live pairs advance one
// decision, never settle it here. A pending entry is left as it was.
#define main unused_observer52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_garrison.hpp"
#include "rules/theater_belief.hpp"
#include <algorithm>

#ifdef TRACE243
#include "rules/decision_observer.hpp"
namespace {
struct Trace : DecisionObserver {
    void front_candidate(const CombatSnapshot&,int,const FrontOrder&,const TheaterBeliefState*,
                         std::span<const std::uint8_t>,FrontMission,int,int,int,int,int,bool) override {}
    void national_review(const JointDecisionTrace&, const CombatSnapshot&) override {}
    void relief_moves(std::span<const int> offers) override {std::cout<<"H\t"<<offers.size()<<'\n';}
    void routine_bypass() override {}
    void oep_candidate(int,int,bool,bool) override {}
    void before_action(const CombatSnapshot&,int,std::string_view,int,int) override {}
    void after_action(const CombatSnapshot&,bool,const AttackResult*) override {}
    void oep_decision(const OepDecisionTelemetry& r) override {
        std::cout<<"O\t"<<r.anchor_tile<<'\t'<<r.anchor_unit_id<<'\t'<<r.sector<<'\t'
                 <<r.directive_target<<'\t'<<r.chosen_unit_id<<'\t'<<r.outcome<<'\t'
                 <<r.non_wait_actions<<'\t'<<r.baseline_score<<'\t'<<r.best_total_score<<'\n';
    }
    void opportunity(const CombatSnapshot& b,const CombatDefinitions& d,int c,
                     const PlanObservation& o,const std::optional<AiPlan>& plan) override {
        const auto order=o.order.value_or(FrontOrder{});
        const auto& n=b.countries.at(c);
        std::cout<<"L\t"<<o.source<<'\t'<<o.planner_owner<<'\t'<<order.sector<<'\t'<<order.target<<'\t'
                 <<o.anchor<<'\t'<<(plan?plan->source:-1)<<'\t'<<(plan?plan->intermediate:-1)<<'\n';
        const auto vis=compute_theater_visibility(b,d,c);
        for (auto tile:n.territory_order) {
            if(!b.tiles[tile].construction || !city_entry_threatened(b,d,tile,vis))continue;
            auto guard=assign_city_guard(b,d,c,tile,true,0,vis);
            std::cout<<"C\t"<<tile<<'\t'<<guard.holder<<'\t'<<guard.relief<<'\t'
                     <<(guard.relief<0?0:b.tiles[guard.relief].unit->identity)<<'\n';
        }
    }
} trace243;
}
#endif
int main(int argc, char** argv) try {
    if (argc!=3 || !SetThreadAffinityMask(GetCurrentThread(),1)) return 2;
    const fs::path assets = argv[1], folder = argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d = content::read_combat_catalog(file).definitions;
    const auto cid = read_file_text(assets/"content-id.txt");
    std::string path, hash;
    int mode,key;
    while (std::cin >> key >> path >> hash >> mode) {
        const auto bytes = tools::read_file(folder/path);
        if (sha(bytes) != hash || mode != 0) throw std::logic_error("input identity");
        const auto orig = persistence::decode_game_save(bytes,cid,d);
        auto g=orig.state;
        const auto c = g.turn.current_country;
        auto& b=g.position;
        const auto& country=b.countries.at(c);
        if (!CandidateDecision::built || orig.format_version!=29 || g.battle.player_won ||
            !candidate_theater_policy(b,g.battle,AiPolicy::enhanced)) throw std::logic_error("world");
        const CandidateDecision candidate(c,true);
        const auto vis=compute_theater_visibility(b,d,c);
        int visited=0, occupied=0, threats=0, available=0, anon=0, calls=0, named=0;
        for (int target : country.territory_order) {
            const auto& tile=b.tiles[target];
            if (!tile.construction || tile.terrain_id==1 || tile.guest_country ||
                !city_entry_threatened(b,d,target,vis)) continue;
            ++visited;
            occupied+=tile.unit.has_value();
            const auto trigger=threatened_objective(b,d,c,target,true,vis);
            threats+=trigger>0;
            const auto proposed=assign_city_guard(b,d,c,target,true,0,vis);
            const int source=proposed.relief;
            const auto actor=source<0?0:b.tiles[source].unit->identity;
            available+=source>=0;
            const auto next=relieve_besieged_city(b,d,c,target,g.bounds,0,vis);
            anon+=next.has_value();
            std::cout<<"T\t"<<key<<'\t'<<target<<'\t'<<trigger<<'\t'<<proposed.holder<<'\t'<<source<<'\t'
                     <<actor<<'\t'<<(next?next->source:-1)<<'\t'<<(next?next->intermediate:-1)<<'\n';
            for (const auto& [area,order]:country.theater_directives) {
                if (order.target!=target || order.mission!=FrontMission::defend) continue;
                for (auto uid:order.assigned_reserves) {
                    ++calls;
                    const auto plan=relieve_besieged_city(b,d,c,target,g.bounds,uid,vis);
                    named+=plan.has_value();
                    std::cout<<"R\t"<<key<<'\t'<<target<<'\t'<<area<<'\t'<<uid<<'\t'
                             <<(plan?plan->source:-1)<<'\t'<<(plan?plan->intermediate:-1)<<'\n';
                }
            }
        }
        if (g!=orig.state || random_state(g)!=random_state(orig.state)) throw std::logic_error("side effects");
        std::cout<<"S\t"<<key<<'\t'<<c<<'\t'<<g.battle.round<<'\t'<<visited<<'\t'<<occupied<<'\t'
                 <<threats<<'\t'<<available<<'\t'<<anon<<'\t'<<calls<<'\t'<<named<<'\n';
        if (key<1000 && !g.ai.submitted) {
            if (!computer_turn(b,c) || g.ai.followup || g.turn.prompt!=TurnPrompt::none)
                throw std::logic_error("authority");
#ifdef TRACE243
            decision_observer=&trace243;
#endif
            JointDecisionTrace trace;
            const auto outcome=advance_ai_tick(b,d,g.battle,g.turn,g.headquarters,g.ai,g.bounds,g.battle_random,
                                                g.platform_random,false,AiPolicy::enhanced,&g.strategy_random,&trace);
            if (trace.nodes_evaluated>96) throw std::logic_error("budget");
            std::cout<<"A\t"<<key<<'\t'<<int(outcome.status)<<'\t'<<(g.ai.submitted?int(g.ai.submitted->kind):-1)
                     <<'\t'<<(g.ai.submitted?g.ai.submitted->source:-1)<<'\t'
                     <<(g.ai.submitted?g.ai.submitted->target:-1)<<'\t'<<trace.nodes_evaluated<<'\t'
                     <<trace.chosen_candidate_id<<'\t'<<digest(random_state(g))<<'\t'
                     <<sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport))<<'\n';
        }
    }
    return std::cin.eof() && std::cout?0:2;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
