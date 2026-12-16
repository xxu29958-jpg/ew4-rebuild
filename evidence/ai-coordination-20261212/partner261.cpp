// Inspect the real fixture one condition at a time under the default 96-node cap.
#define main archived_counterplay
#include "player_counterplay_test.cpp"
#undef main

int replay261() try {
    const auto defs=make_defs();
    for (const bool active:{false,true}) {
        CandidateDecision scope(0,active);
        auto game=two_fronts();
        auto& board=game.position;
        auto& ally=board.countries.emplace(2,CombatCountrySnapshot{1,true,0.0f}).first->second;
        ally.resources={300,100,500};
        const auto corps=place_unit(game,2,52,0,130,1);
        place_city(game,2,51,0,3,2,1);
        place_unit(game,1,53,0,110,1);
        for(int mode=0;mode<3;++mode) {
            if(mode) {
                auto& signal=ally.theater_directives[1];
                signal.sector=1;
                signal.target=mode==1?54:51;
                signal.mission=mode==1?FrontMission::advance:FrontMission::defend;
                signal.reviewed_round=signal.committed_round=game.battle.round;
                signal.assigned_reserves={corps};
            }
            const auto t=evaluate_theater_joint_tree(board,defs,game.battle,0);
            if(!t.chosen()||t.nodes_evaluated>96)throw std::logic_error("scope");
            std::cout<<"R "<<active<<' '<<mode<<' '<<t.chosen_candidate_id<<' '<<t.nodes_evaluated<<' '<<t.info_set_hash<<'\n';
            for(const auto& c:t.candidates) {
                std::cout<<"C "<<c.id<<' '<<c.label<<' '<<c.nodes_evaluated<<' '<<c.base_score<<' '<<c.total_score
                         <<' '<<c.expected_belief_score<<' '<<c.worst_belief_score<<' '<<c.anticipated_counter.kind
                         <<' '<<c.counteraction_kind;
                for(const auto& z:c.directives) {
                    std::cout<<" | "<<z.sector<<'/'<<int(z.mission)<<'/'<<z.target<<'/'<<z.priority<<'/'<<z.budget_floor.money<<'/'<<z.budget_floor.industry;
                    for(auto id:z.assigned_reserves)std::cout<<'/'<<id;
                }
                std::cout<<'\n';
            }
        }
    }
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}

// Define REPLAY_253 for the previous offline component experiment only.
#ifdef REPLAY_253
#include "echo253.hpp"
int main() {
    for(int i=0;i<4;++i) {
        audit253::mask=i;
        audit253::counts={};
        std::cout<<"T "<<i<<'\n';
        if(replay261())return 1;
        audit253::emit();
    }
    return 0;
}
#else
int main() { return replay261(); }
#endif
