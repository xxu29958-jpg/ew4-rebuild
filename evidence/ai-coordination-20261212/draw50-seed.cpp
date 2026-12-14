// Isolate the planner's draw seed at the UK review. Do not alter the information set or submitted games.
#include "rules/theater_joint_internal.hpp"
std::uint64_t study_sample_seed = 0;
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_execution.hpp"
#include "rules/territory.hpp"
#include "runtime/battle_messages.hpp"
#include <set>
#include "rules/ai_tactics.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;
std::string text_file(const fs::path& p) {
    const auto bytes=tools::read_file(p);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
template<typename... Args> void row(const char* kind,Args... data) {
    std::cout<<kind;
    ((std::cout<<'\t'<<data),...);
    std::cout<<'\n';
}
int main(int argc,char** argv) try {
    if (argc!=4) throw std::invalid_argument("assets before after");
    const fs::path assets=argv[1];
    std::istringstream catalog(text_file(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto read=[&](const char* file) {
        return persistence::decode_game_save(tools::read_file(file),text_file(assets/"content-id.txt"),defs).state;
    };
    auto before=read(argv[2]),after=read(argv[3]);
    const auto require=[](bool ok,const char* message) {
        if(!ok) throw std::logic_error(message);
    };
    const auto same_random=[](const auto& a,const auto& b) {
        return a.battle_random.state()==b.battle_random.state() &&
               a.platform_random.state()==b.platform_random.state() &&
               a.strategy_random.state()==b.strategy_random.state();
    };
    for(auto* g:{&before,&after}) {
        require(g->battle.round==32 && g->turn.current_country==0 && g->position.delegated_turn,
                "Expected R32 delegated handover");
        const int ran=runtime::advance_computer_batch(*g,defs,AiPolicy::enhanced,8);
        require(ran==8 && g->turn.current_country==1 && !g->ai.submitted && !g->ai.followup &&
                g->turn.prompt==TurnPrompt::none && !g->battle.player_won,"UK review missing");
    }
    const auto& a=before.position;
    const auto& b=after.position;
    require(a.countries.at(1)==b.countries.at(1) && before.turn==after.turn && before.battle==after.battle &&
            same_random(before,after) && a.diplomacy==b.diplomacy && a.grid==b.grid,"Control mismatch");
    const auto va=compute_theater_visibility(a,defs,1);
    const auto vb=compute_theater_visibility(b,defs,1);
    const auto roster=[&](const CombatSnapshot& board) {
        std::map<std::uint64_t,std::pair<int,int>> result;
        for(const auto& cell:board.tiles) if(cell.unit) {
            require(result.try_emplace(cell.unit->identity,cell.force_country().value(),cell.unit->strength).second,
                    "Duplicate identity");
        }
        return result;
    };
    const auto source_roster=roster(a);
    require(source_roster==roster(b),"A roster or strength changed");
    const auto hash=[&](const auto& g,const auto& v) {
        CandidateDecision scope(1,true);
        return build_theater_belief_state(g.position,defs,g.battle,1,v).info_set_hash;
    };
    const std::array<std::uint64_t,2> seeds{hash(before,va),hash(after,vb)};
    require(seeds[0]!=seeds[1] && seeds[0] && seeds[1],"Expected two distinct draw seeds");
    int added=0, lost=0,enemy_changes=0;
    for(int t=0;t<a.grid.tile_count();++t) {
        const bool prior=is_tile_directly_visible(a,va,t);
        const bool actual=is_tile_directly_visible(b,vb,t);
        lost+=prior&&!actual;
        added+=actual&&!prior;
        if(prior!=actual && (actual?b:a).tiles.at(t).unit &&
           tile_hostile_to(actual?b:a,1,(actual?b:a).tiles.at(t))) ++enemy_changes;
    }
    row("sight",added,lost,enemy_changes,countries_allied(a,1,9),int(a.geographic_sectors.at(26414)),
        int(b.geographic_sectors.at(26197)),a.grid.distance(26414,5919),b.grid.distance(26197,6775));
    std::array<JointDecisionTrace,4> trials;
    for(int side:{0,1})for(int seed:{0,1}) {
        const auto& parent=side?after:before;
        auto g=parent;
        auto& trace=trials.at(2*side+seed);
        study_sample_seed=seeds.at(seed);
        const auto first=runtime::advance_computer_play(g,defs,AiPolicy::enhanced,&trace);
        study_sample_seed=0;
        require(trace.country==1 && trace.round==32 && trace.chosen() && trace.nodes_evaluated<=96 &&
                trace.info_set_hash==seeds.at(side) && first.plan && same_random(g,parent),"Review drift");
        const auto& d=g.position.countries.at(1).theater_directives.at(6);
        row("group",side,seed,trace.info_set_hash,seeds.at(seed),trace.nodes_evaluated,
            trace.candidates.size(),trace.ordinary_shortlist_count,trace.surge_admitted,trace.adjudication_mode,
            trace.adjudication_panel_draws,trace.adjudication_panel_horizon,trace.adjudication_finalists,
            trace.chosen_candidate_id,trace.chosen()->total_score,d.target,int(d.mission),
            trace.screen_nodes_spent,trace.contender_nodes_spent,trace.final_nodes_spent);
        std::set<decltype(theater_joint_detail::commitment_signature(JointCandidate{}))> unique;
        for(const auto& c:trace.candidates) {
            if(c.feasible) require(unique.insert(theater_joint_detail::commitment_signature(c)).second,"Duplicate order");
            row("score",side,seed,c.id,c.label,c.from_widening,c.feasible,c.root_visits,c.nodes_evaluated,
                c.base_score,c.allocator_stage_reached,c.effective_visits,c.search_horizon,c.expected_belief_score,
                c.worst_belief_score,c.switch_penalty,c.total_score,c.anticipated_counter.target_sector,
                c.anticipated_counter.kind,c.binding_determinization);
            if(side!=seed) continue;
            for(const auto& dir:c.directives){
                std::string ids, dep;
                for(auto i:dir.assigned_reserves) {
                    if(!ids.empty())ids+=",";
                    ids+=std::to_string(i);
                }
                for(auto [i,t]:dir.reserve_departures) {
                    if(!dep.empty())dep+=",";
                    dep+=std::to_string(i)+"@"+std::to_string(t);
                }
                row("order",side,c.id,dir.sector,int(dir.mission),dir.target,dir.priority,dir.budget_floor.money,
                    dir.budget_floor.industry,dir.budget_floor.food,dir.committed_round,dir.reviewed_round,
                    dir.lead_commander_id,ids.empty()?"-":ids,dep.empty()?"-":dep);
            }
        }
    }
    for(int seed:{0,1}) {
        auto lhs=trials[seed];
        const auto& rhs=trials[2+seed];
        lhs.info_set_hash=rhs.info_set_hash;
        row("same_draw",seed,lhs==rhs,lhs.summaries==rhs.summaries,lhs.contacts==rhs.contacts,
            lhs.candidates==rhs.candidates,lhs.chosen_candidate_id==rhs.chosen_candidate_id);
    }
    const auto& old=trials[0];
    const auto& now=trials[3];
    row("natural",old.summaries==now.summaries,old.contacts==now.contacts,
        old.sector_posture_priors==now.sector_posture_priors);
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
