// Observe bounded continuations, one controller cycle at most, with the
// controller flags and initiative in each archived game left untouched.
#define main capture_import
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_allegiance.hpp"

int main(int argc,char**argv)try{
    if(argc!=2)return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key,path,hash;
    std::cout<<"key\tstep\tround\tseat\tname\thostile\tstatus\tview\tgoal\tanchor\top\tfrom\tto\tdeferred"
               "\tunit\thp\tother\towner\tother_hp\taccepted\tself_loss\tother_loss\tsplash\tclaims\tcities"
               "\tbuilding\tnew_host\tqueued\tfood\tmoney\tindustry\trng\tstate\n";
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        auto g=orig.state;
        if(g.ai.submitted || orig.format_version!=29)throw std::logic_error("initial "+key);
        const int first=g.turn.current_country, start_round=g.battle.round;
        const auto& b=g.position;
        auto encode=[&](){return sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport));};
        int n=0;
        bool passed=false;
        const char* reason="bound";
        for(;n<4096;++n){
            if(g.battle.player_won){reason="ended";break;}
            const int seat=g.turn.current_country;
            if((passed && seat==first) || g.battle.round>start_round+1 || (g.battle.round>start_round && seat>first)){
                reason="cycle";break;
            }
            if(!computer_turn(b,seat)){reason="player";break;}
            int prompts=0;
            while(g.turn.prompt!=TurnPrompt::none){
                if(++prompts>64)throw std::logic_error("prompts");
                acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
            }
            if(g.battle.player_won){reason="acknowledged_terminal";break;}
            if(g.turn.current_country!=seat || !computer_turn(b,seat)){reason="prompt_boundary";break;}
            const auto name=b.countries.at(seat).name;
            const int round=g.battle.round;
            const bool enemy=countries_hostile(b,first,seat);
            Record52 record;
            decision_observer=&record;
            const auto res=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            decision_observer=nullptr;
            const auto plan=res.plan.value_or(AiPlan{});
            const auto c=g.ai.submitted;
            const int from=c?c->source:plan.source,to=c?c->target:plan.intermediate;
            const auto a=at(b,d,from),z=at(b,d,to);
            int ok=-1,own=0,other=0,splash=0,claims=0,cities=0;
            if(c){
                if(c->country!=seat)throw std::logic_error("wrong controller");
                const auto settled=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
                if(!settled.action || settled.action->command!=*c)throw std::logic_error("command mismatch");
                ok=accepted(*settled.action);
                if(const auto* m=std::get_if<MovementResult>(&settled.action->action);ok&&m){
                    if(!a.id||a.id!=at(b,d,to).id||a.owner!=seat)throw std::logic_error("arrival");
                    for(const auto& ch:m->territory_changes){
                        const auto& tile=b.tiles.at(ch.tile);
                        if((tile.terrain_id==1&&!tile.construction)||ch.before==seat||ch.after!=seat)continue;
                        ++claims;
                        if(tile.construction&&tile.construction->type==0)++cities;
                    }
                }
                if(const auto* hit=std::get_if<AttackResult>(&settled.action->action);ok&&hit){
                    if(!a.id||!z.id||a.owner!=seat||hit->damage_steps.size()<2)throw std::logic_error("exchange");
                    own=std::min(a.hp,hit->damage_steps[0].damage);
                    other=std::min(z.hp,hit->damage_steps[1].damage);
                    splash=hit->side_damage;
                }
            }
            const auto funds=b.countries.at(seat).resources;
            std::cout<<key<<'\t'<<n<<'\t'<<round<<'\t'<<seat<<'\t'<<name<<'\t'<<enemy<<'\t'<<int(res.status)
                     <<'\t'<<record.t.outcome<<'\t'<<record.target<<'\t'<<record.anchor
                     <<'\t'<<(c?int(c->kind):-1)<<'\t'<<from<<'\t'<<to<<'\t'<<plan.destination
                     <<'\t'<<a.id<<'\t'<<a.hp<<'\t'<<z.id<<'\t'<<z.owner<<'\t'<<z.hp<<'\t'<<ok
                     <<'\t'<<own<<'\t'<<other<<'\t'<<splash<<'\t'<<claims<<'\t'<<cities
                     <<'\t'<<z.building<<'\t'<<at(b,d,to).host<<'\t'<<bool(g.ai.followup)
                     <<'\t'<<funds.food<<'\t'<<funds.money<<'\t'<<funds.industry
                     <<'\t'<<digest(random_state(g))<<'\t'<<(n==0?encode():"-")<<'\n';
            if(res.status==AiTickStatus::country_advanced){passed=true;std::cout.flush();}
        }
        std::cerr<<key<<'\t'<<first<<'\t'<<n<<'\t'<<reason<<'\t'<<g.battle.round<<'\t'<<g.turn.current_country<<'\n';
    }
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
