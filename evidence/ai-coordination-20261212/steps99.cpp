// Short continuations of existing checkpoints. No tuning, side changes or save writes.
#define main capture_import
#include "parents52-capture.cpp"
#undef main
#include "rules/attack_targets.hpp"

int main(int argc,char** argv) try {
    if(argc!=3)return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key,path,hash;
    const int limit=std::stoi(argv[2]);
    std::cout<<"key\ti\tround\tseat\tstatus\tvia\tplanner\tanchor\torder\tgoal\toutcome\tcount\tchosen\tinitial"
               "\ts1\ts2\ttotal\tactive\tkind\tunit\tsrc\tland\ttarget\tcmd\tok\tself\tother\tsplash\tclaimed\tcities"
               "\topp\towner\thp\topp_hp\toptions\tfollow\tend_follow\tname\tportfolio\tplanned\tsettled\trng\n";
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        auto g=orig.state;
        if(g.ai.submitted || orig.format_version!=29)throw std::logic_error("initial "+key);
        const int first=g.turn.current_country;
        for(int step=0;step<limit;++step){
        int prompts=0;
        while(g.turn.prompt!=TurnPrompt::none){
            if(++prompts>64)throw std::logic_error("prompts");
            acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
        }
        const auto seat=g.turn.current_country;
        if(g.battle.player_won||seat!=first||!computer_turn(g.position,seat))break;
        const auto initial=g;
        Record52 record;
        decision_observer=&record;
        auto res=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
        decision_observer=nullptr;
        const auto& t=record.t;
        const auto submitted=g.ai.submitted;
        const auto plan=res.plan.value_or(AiPlan{});
        const auto a=at(initial.position,d,submitted?submitted->source:plan.source);
        const auto z=at(initial.position,d,submitted?submitted->target:plan.intermediate);
        const auto h=[&](const runtime::GameState& b){return sha(persistence::encode_game_save(b,orig.generation,d,orig.viewport));};
        const auto ph=step==0?h(g):"-";
        std::ostringstream cmd;
        int ok=-1,own=0,enemy=0,splash=0,claims=0,cities=0;
        if(submitted){
            const auto c=*submitted;
            if(c.country!=seat)throw std::logic_error("wrong controller");
            const auto settled=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            if(!settled.action || settled.action->command!=c)throw std::logic_error("lost "+key);
            ok=accepted(*settled.action);
            cmd<<int(c.kind)<<','<<c.country<<','<<c.source<<','<<c.target<<','<<c.card<<','<<c.offer<<','<<c.instant;
            if(const auto* m=std::get_if<MovementResult>(&settled.action->action);ok && m){
                if(!a.id || a.id!=at(g.position,d,c.target).id || a.owner!=seat)throw std::logic_error("arrival "+key);
                for(const auto& ch:m->territory_changes){
                    const auto& tile=g.position.tiles.at(ch.tile);
                    if((tile.terrain_id==1 && !tile.construction) || ch.before==seat || ch.after!=seat)continue;
                    ++claims;
                    if(tile.construction && tile.construction->type==0)++cities;
                }
            }
            if(const auto* hit=std::get_if<AttackResult>(&settled.action->action);ok && hit){
                if(!a.id || !z.id || a.owner!=seat || hit->damage_steps.size()<2)throw std::logic_error("fight "+key);
                own=std::min(a.hp,hit->damage_steps[0].damage);
                enemy=std::min(z.hp,hit->damage_steps[1].damage);
                splash=hit->side_damage;
            }
        }else cmd<<"-";

        int options=-1;
        if(a.id && plan.source>=0 && plan.source<int(initial.position.tiles.size()) && initial.position.tiles[plan.source].unit)
            options=int(attack_targets(initial.position,d,plan.source).size());
        std::cout<<key<<'\t'<<step<<'\t'<<initial.battle.round<<'\t'<<seat<<'\t'<<int(res.status)<<'\t'
                 <<record.via<<'\t'<<record.planner<<'\t'<<record.anchor<<'\t'<<record.task<<'\t'<<record.target<<'\t'
                 <<t.outcome<<'\t'<<record.count<<'\t'<<t.chosen_unit_tile<<'\t'<<t.baseline_score<<'\t'
                 <<t.best_ply1_score<<'\t'<<t.best_ply2_delta<<'\t'<<t.best_total_score<<'\t'<<t.non_wait_actions<<'\t'
                 <<(res.plan?int(plan.kind):-1)<<'\t'<<a.id<<'\t'<<plan.source<<'\t'<<plan.intermediate<<'\t'<<plan.destination<<'\t'
                 <<cmd.str()<<'\t'<<ok<<'\t'<<own<<'\t'<<enemy<<'\t'<<splash<<'\t'<<claims<<'\t'<<cities<<'\t'
                 <<z.id<<'\t'<<z.owner<<'\t'<<a.hp<<'\t'<<z.hp<<'\t'<<options<<'\t'<<bool(initial.ai.followup)
                 <<'\t'<<bool(g.ai.followup)<<'\t'<<initial.position.countries.at(seat).name<<'\t'
                 <<(record.portfolio.empty()?"-":record.portfolio)<<'\t'<<ph<<'\t'<<(step?"-":h(g))<<'\t'
                 <<digest(random_state(g))<<std::endl;
        if(res.status==AiTickStatus::country_advanced || g.battle.player_won)break;
        }
    }
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
