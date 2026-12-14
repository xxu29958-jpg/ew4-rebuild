// Query the tactical planner at matched, visible conditional roots, then settle its immediate order on a copy.
// Stream: key SHA256 anchor mover endpoint save_path. Supply the matching catalog root as argv[1].
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_oep_internal.hpp"
#include "rules/attack_action.hpp"
#include "rules/movement_action.hpp"
#include <algorithm>
#include <set>
using namespace ew4::rules::oep_detail;
int main(int argc,char**argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tanchor\tmover\ttarget\tseed\tresult\tcalls\ttrial1\ttrial2\ttrial3\treplay\treused1\treusedh"
               "\tply1\tply2\tply3\ttotal\trank\tkind\tsource\tdest\tattack\tmoved\tstruck\ttaken\tdealt\trng\tend\tportfolio\n";
    int anchor,mover,target;
    std::string key,hash,path;
    while(std::cin>>key>>hash>>anchor>>mover>>target>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        auto ready=orig.state;
        std::string prompts;
        while(ready.turn.prompt!=TurnPrompt::none){
            if(prompts.size()>=64)throw std::logic_error("prompts "+key);
            prompts+=std::to_string(int(ready.turn.prompt));
            acknowledge_turn_prompt(ready.position,d,ready.battle,ready.turn,ready.battle_random);
        }
        auto g=ready;
        const int seat=g.turn.current_country;
        if(g.ai.submitted || g.battle.player_won || g.turn.prompt!=TurnPrompt::none ||
           !computer_turn(g.position,seat))throw std::logic_error("phase "+key);
        const CandidateDecision decision(seat,true);
        const auto& b=g.position;
        const auto vis=compute_theater_visibility(b,d,seat);
        const auto belief=build_theater_belief_state(b,d,g.battle,seat,vis);
        const AiSearchBounds bounds{0,0,b.grid.width,b.grid.height};
        Record52 pre;
        decision_observer=&pre;
        OepClusterDiagnostics stats{};
        const auto choice=plan_oep_tactical_action(b,d,g.battle,seat,bounds,{anchor,{}},nullptr,vis,&belief,&stats,{});
        decision_observer=nullptr;
        if(!stats.ran_oep || pre.count!=1)throw std::logic_error("no plan "+key);
        const auto plan=choice.value_or(AiPlan{});
        if(random_state(g)!=random_state(ready))throw std::logic_error("random drift");
        int moved=-1,struck=-1,taken=0,dealt=0;
        // Conditional root with no national directive. Check only the resulting
        // direct order, including the nominal follow-up if it is still available.
        const auto hit=[&](int src,int dst){
            const auto x=execute_attack(g.position,d,{seat,src,dst,false,false},g.battle,g.headquarters,
                                        g.battle_random,g.platform_random);
            struck=int(x.status==AttackStatus::applied);
            if(struck){
                taken=x.main_damage.damage_to_attacker;
                dealt=x.main_damage.damage_to_defender;
            }
        };
        if(choice){
            if(plan.kind==AiPlanKind::attack)hit(plan.source,plan.intermediate);
            else if(plan.kind==AiPlanKind::move_or_wait||plan.kind==AiPlanKind::move_attack){
                if(plan.source!=plan.intermediate){
                    const auto step=execute_movement(g.position,d,seat,plan.source,plan.intermediate,g.battle,
                        g.battle_random,g.platform_random,false,&g.headquarters,vis);
                    moved=int(step.status==MovementStatus::applied);
                    if(moved&&plan.kind==AiPlanKind::move_attack)hit(plan.intermediate,plan.destination);
                }
            }else throw std::logic_error("unexpected plan");
        }
        std::cout<<key<<'\t'<<anchor<<'\t'<<mover<<'\t'<<target<<'\t'<<stats.seed_hash<<'\t'<<pre.t.outcome
                 <<'\t'<<pre.count<<'\t'<<stats.total_ply1_evals<<'\t'<<stats.total_ply2_evals<<'\t'<<stats.total_ply3_evals
                 <<'\t'<<stats.ply1_replays<<'\t'<<stats.reused_ply1<<'\t'<<stats.reused_horizons
                 <<'\t'<<stats.best_ply1_score<<'\t'<<stats.best_ply2_delta<<'\t'<<stats.best_ply3_gain
                 <<'\t'<<stats.best_total_score<<'\t'<<stats.selected_rank<<'\t'<<(choice?int(plan.kind):0)
                 <<'\t'<<plan.source<<'\t'<<plan.intermediate<<'\t'<<plan.destination<<'\t'<<moved<<'\t'<<struck
                 <<'\t'<<taken<<'\t'<<dealt<<'\t'<<digest(random_state(g))
                 <<'\t'<<sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport))<<'\t'<<pre.portfolio<<'\n';
    }
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
