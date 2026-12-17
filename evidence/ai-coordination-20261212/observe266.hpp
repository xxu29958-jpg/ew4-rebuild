#pragma once

#include "rules/theater_joint_tree.hpp"
#include "rules/calibrated_combat_model.hpp"

#include <bit>
#include <cstdio>
#include <cstdint>
#include <iomanip>
#include <sstream>

namespace audit266 {
using namespace ew4::rules;

inline void prediction(char tag, const CombatFeatureVector& fv, std::initializer_list<float> values) {
    std::fprintf(stderr,"%c",tag);
    for(float v:fv.x) std::fprintf(stderr," %08x",std::bit_cast<unsigned>(v));
    for(float v:values) std::fprintf(stderr," %08x",std::bit_cast<unsigned>(v));
    std::fputc('\n',stderr);
}

inline void decisions(const JointDecisionTrace& trace,int seat,int cycle,int cap) {
    std::ostringstream s;
    s<<"P "<<seat<<' '<<cycle<<' '<<cap<<' '<<trace.nodes_evaluated<<' '<<int(trace.adjudicated.basis)
     <<' '<<trace.chosen_candidate_id<<' '<<trace.candidates.size()<<' '<<trace.screen_path.reference;
    for(const auto& f:trace.screen_path.levels)
        s<<' '<<f.value.value_or(0)<<' '<<f.support<<' '<<f.ties<<' '<<f.witness;
    const auto list=[&](const auto& v) {
        s<<' '<<v.size();
        for(auto t:v) s<<' '<<t;
    };
    list(trace.adjudicated.slots);
    s<<'\n';
    for(const auto& c:trace.candidates) {
        s<<"C "<<c.id<<' '<<c.feasible<<' '<<c.from_widening<<' '<<c.nodes_evaluated<<' '<<c.root_visits
         <<' '<<c.belief_draws<<' '<<c.opponent_reply_coverage<<' '<<c.panel_reply_cap<<' '<<c.effective_visits
         <<' '<<c.search_horizon<<' '<<c.risk_support<<' '<<c.allocator_stage_reached<<' '<<c.base_score
         <<' '<<c.total_score<<' '<<c.expected_belief_score<<' '<<c.worst_belief_score<<' '<<c.adversary_penalty
         <<' '<<c.counter_mitigation_bonus<<' '<<c.switch_penalty<<' '<<std::quoted(c.label)
         <<' '<<std::quoted(c.infeasibility_reason)<<' '<<bool(c.surge);
        if(c.surge) {
            const auto& u=*c.surge;
            s<<' '<<u.country<<' '<<u.round<<' '<<u.sector<<' '<<u.target<<' '<<u.approach
             <<' '<<u.defender<<' '<<u.vanguard<<' '<<u.reserve<<' '<<u.prep;
        }
        s<<' '<<c.directives.size();
        for(const auto& d:c.directives) {
            s<<' '<<d.sector<<' '<<int(d.mission)<<' '<<d.target<<' '<<d.priority
             <<' '<<d.budget_floor.money<<' '<<d.budget_floor.industry<<' '<<d.budget_floor.food
             <<' '<<d.committed_round<<' '<<d.reviewed_round<<' '<<d.lead_commander_id;
            list(d.assigned_reserves);
            s<<' '<<d.reserve_departures.size();
            for(const auto& [id,when]:d.reserve_departures) s<<' '<<id<<' '<<when;
        }
        const auto& opp=c.anticipated_counter;
        s<<' '<<opp.target_sector<<' '<<opp.estimated_pressure<<' '<<opp.threatened_link
         <<' '<<std::quoted(opp.kind)<<' '<<opp.actor_unit_id<<' '<<opp.from_tile<<' '<<opp.to_tile
         <<' '<<opp.eta_rounds;
        list(opp.path);
        list(c.counter_mitigation_sectors);
        s<<' '<<std::quoted(c.counteraction_kind)<<' '<<c.counter_unit_id<<' '<<c.counter_from_tile
         <<' '<<c.counter_to_tile<<' '<<c.counter_eta_rounds;
        list(c.counter_path);
        s<<' '<<std::quoted(c.execution_bindings)<<' '<<c.projected_cities_held_delta<<' '<<c.projected_supply_delta
         <<' '<<std::quoted(c.doctrine_tag)<<' '<<std::quoted(c.commander_attribution)
         <<' '<<std::quoted(c.binding_determinization)<<'\n';
    }
    std::fputs(s.str().c_str(),stderr);
}
} // namespace audit266
