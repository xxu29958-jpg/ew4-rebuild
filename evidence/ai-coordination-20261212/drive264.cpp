// Read the current controller until handover. No revision of frozen saves.
#define main unused_selection52
#include "parents52-capture.cpp"
#undef main
#undef near
#include "readback254.hpp"
#include <fstream>
using audit253::tick;
int main(int argc,char**argv) try {
    if(argc!=3)return 2;
    const fs::path assets=argv[1];
    std::ofstream audit(argv[2]);
    audit.exceptions(std::ios::badbit|std::ios::failbit);
    observe262::stream=&audit;
    readback254::live=true;
    decision_observer=&readback254::observer;
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key,hash,path;
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)) {
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        if(orig.format_version!=29)throw std::logic_error("version");
        auto g=orig.state;
        const auto state=[&] {
            return sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport));
        };
        int prompts=0;
        const auto acknowledge=[&] {
            if(++prompts>128)throw std::logic_error("prompt");
            acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
        };
        while(g.turn.prompt!=TurnPrompt::none && !g.battle.player_won)acknowledge();
        const int seat=g.turn.current_country,cycle=g.battle.round;
        const auto eligible=[&] {
            return !g.battle.player_won && g.turn.current_country==seat && g.battle.round==cycle &&
                   computer_turn(g.position,seat);
        };
        if(!eligible() || g.ai.submitted)throw std::logic_error("ineligible "+key);
        audit<<"@ "<<key<<'\n';
        std::cout<<"@ "<<key<<' '<<hash<<' '<<seat<<' '<<cycle<<' '<<state()<<' '
                 <<digest(random_state(g))<<' '<<prompts<<'\n';
        tick=0;
        observe262::proposed.clear();
        observe262::menu.clear();
        readback254::observer={};
        observe262::boundary(seat,cycle);
        while(eligible()){
            if (++tick>8192)throw std::logic_error("step guard");
            if(g.turn.prompt!=TurnPrompt::none){
                acknowledge();
                std::cout<<"! "<<tick<<'\n';
                continue;
            }
            const auto prev=g.ai.submitted;
            const auto id=prev?readback254::id(g.position,prev->source):0;
            const auto before=digest(random_state(g));
            const auto step=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            if(prev){
                if(!step.action||step.action->command!=*prev||prev->country!=seat)
                    throw std::logic_error("action "+key);
                const auto& c=*prev;
                std::cout<<"$ "<<tick<<' '<<id<<' '<<int(c.kind)<<' '<<c.source<<' '<<c.target
                         <<' '<<c.card<<' '<<c.offer<<' '<<c.instant<<' '<<accepted(*step.action)<<'\n';
            }
            std::cout<<"~ "<<tick<<' '<<int(step.status)<<' '<<before<<' '<<digest(random_state(g))<<'\n';
        }
        std::cout<<"= "<<tick<<' '<<g.turn.current_country<<' '<<g.battle.round<<' '<<state()<<' '
                 <<digest(random_state(g))<<' '<<prompts<<' '<<bool(g.battle.player_won)<<'\n'<<std::flush;
    }
    audit.flush();
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
