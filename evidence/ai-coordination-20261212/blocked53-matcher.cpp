// A disposable observation. Only the old decision drives the real program.
// Both source files are built with their sole public function renamed.
#include "rules/ai_oep_tactics.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_joint_tree.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
extern int tick52;
extern int mode52,calls52;
extern std::string case52;
namespace ew4::rules {
using Inspect52=decltype(plan_oep_tactical_action);
extern Inspect52 old52;
extern Inspect52 revised52;
std::optional<AiPlan> plan_oep_tactical_action(const CombatSnapshot& p, const CombatDefinitions& d,
    const BattleRulesContext& b, int country, AiSearchBounds bounds, const AiUnitRequest& lead,
    const FrontOrder* order, std::span<const std::uint8_t> vis, const TheaterBeliefState* belief,
    OepClusterDiagnostics* diag, const OepClusterConfig& cfg) {
    static int seq52=0;
    case52=std::to_string(tick52)+"-"+std::to_string(++seq52);
    calls52=mode52=0;
    OepClusterDiagnostics s{},t{};
    const auto winner=old52(p,d,b,country,bounds,lead,order,vis,belief,&s,cfg);
    if(diag)*diag=s;
    if(!s.ran_oep)return winner;
    if(calls52!=1)throw std::logic_error("old observation");
    const auto prior=decision_observer;
    const auto sink=operator_counter;
    decision_observer=nullptr;operator_counter=nullptr;
    calls52=0;mode52=1;
    const auto alternative=revised52(p,d,b,country,bounds,lead,order,vis,belief,&t,cfg);
    decision_observer=prior;operator_counter=sink;
    if(!t.ran_oep || s.seed_hash!=t.seed_hash || s.cluster_friendly_count!=t.cluster_friendly_count ||
        s.cluster_enemy_count!=t.cluster_enemy_count || s.surge_seeds!=t.surge_seeds ||
        s.wavefront_builds!=t.wavefront_builds || s.baseline_score!=t.baseline_score || calls52!=1)
        throw std::logic_error("not the same input");
    std::clog<<"decision\t"<<case52<<'\t'<<country<<'\t'<<s.seed_hash<<'\t'<<s.wavefront_builds
             <<'\t'<<s.surge_seeds<<'\t'<<(order?order->target:-1)<<'\t'<<(winner==alternative);
    for(const auto& item:{winner,alternative}) {
        const auto value=item.value_or(AiPlan{});
        std::clog<<'\t'<<(item?int(value.kind):-1)<<'\t'<<value.source<<'\t'<<value.intermediate<<'\t'<<value.destination;
    }
    for (const auto& i:{s,t}) {
        std::clog<<'\t'<<i.total_ply1_evals<<'\t'<<i.ply1_replays<<'\t'<<i.total_ply2_evals<<'\t'<<i.total_ply3_evals
                 <<'\t'<<i.reused_ply1<<'\t'<<i.reused_horizons<<'\t'<<i.selected_rank<<'\t'<<i.cluster_friendly_count;
    }
    std::clog<<'\n';
    return winner;
}
}
