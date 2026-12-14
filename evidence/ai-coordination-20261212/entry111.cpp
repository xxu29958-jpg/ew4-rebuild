// Replay two conditional openings on separate copies of existing saves.
// After matching the checked state, give control back to the same policy on both sides.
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
    std::cout<<"key\tvariant\ttick\tround\tseat\tcountry\tkind\tsrc\tdst\tlead\tdefender\towner\tother"
                 "\tlead_hp\tdef_hp\ttaken\tdealt\tok\tfollow\tnodes\trng\n";
    int kind,source,dest,attack;
    std::string key,hash,path,expected,variant;
    while(std::cin>>key>>hash>>variant>>kind>>source>>dest>>attack>>expected>>std::ws && std::getline(std::cin,path)){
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
        const auto lead=at(g.position,d,source);
        const auto hero=lead.id;
        const int start_round=g.battle.round;
        const auto report=[&](int tick,int now,int who,int type,int src,int dst,const Actor& unit,
                              const Actor& target,int taken,int dealt,int ok,bool follow,int nodes){
            std::cout<<key<<'\t'<<variant<<'\t'<<tick<<'\t'<<now<<'\t'<<who<<'\t'<<g.position.countries.at(who).name
                 <<'\t'<<type<<'\t'<<src<<'\t'<<dst<<'\t'<<unit.id<<'\t'<<target.id<<'\t'<<unit.owner<<'\t'<<target.owner
                 <<'\t'<<unit.hp<<'\t'<<target.hp<<'\t'<<taken<<'\t'<<dealt<<'\t'<<ok<<'\t'<<int(follow)<<'\t'<<nodes
                 <<'\t'<<digest(random_state(g))<<'\n';
        };
        {
            const CandidateDecision decision(seat,true);
            const auto vis=compute_theater_visibility(g.position,d,seat);
            AiPlan plan{-1,source,dest,attack,static_cast<AiPlanKind>(kind)};
            int moved=-1,struck=-1,taken=0,dealt=0;
            const bool choice=true;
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
            if(!moved||!struck||sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport))!=expected)
                throw std::logic_error("conditional opening "+key);
            const int target=plan.kind==AiPlanKind::attack?dest:attack;
            report(0,start_round,seat,kind,source,dest,lead,at(ready.position,d,target),taken,dealt,1,false,0);
        }
        int stop=0,tick=0,issued=0;
        for(;tick<8192;++tick){
            if(g.battle.player_won){stop=1;break;}
            int who=g.turn.current_country;
            if(who==seat && g.battle.round>start_round){stop=2;break;}
            if(g.turn.prompt!=TurnPrompt::none){
                acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
                continue;
            }
            if(!computer_turn(g.position,who)){stop=3;break;}
            if(g.ai.submitted)throw std::logic_error("unsettled");
            const bool follow=g.ai.followup.has_value();
            JointDecisionTrace trace{};
            const int now=g.battle.round;
            runtime::advance_computer_play(g,d,AiPolicy::enhanced,&trace);
            if(trace.nodes_evaluated>96)throw std::logic_error("budget");
            if(!g.ai.submitted)continue;
            const auto c=*g.ai.submitted;
            auto src=at(g.position,d,c.source),dst=at(g.position,d,c.target);
            const auto step=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            if(!step.action || step.action->command!=c)throw std::logic_error("lost "+key);
            int taken=0,dealt=0;
            if(const auto* x=std::get_if<AttackResult>(&step.action->action)){
                taken=x->main_damage.damage_to_attacker;
                dealt=x->main_damage.damage_to_defender;
            }
            report(tick+1,now,who,int(c.kind),c.source,c.target,src,dst,taken,dealt,accepted(*step.action),
                   follow,trace.nodes_evaluated);
            ++issued;
        }
        if(!stop)throw std::logic_error("tick limit");
        int loc=-1,hp=0;
        for(int i=0;i<int(g.position.tiles.size());++i)
            if(auto u=at(g.position,d,i); u.id==hero){loc=i;hp=u.hp;break;}
        std::cerr<<key<<'\t'<<variant<<'\t'<<tick<<'\t'<<issued<<'\t'<<stop<<'\t'<<g.turn.current_country
                 <<'\t'<<g.battle.round<<'\t'<<hero<<'\t'<<loc<<'\t'<<hp<<'\n';
    }
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
