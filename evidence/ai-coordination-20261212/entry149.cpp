#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "probe149.hpp"
int main(int argc,char**argv) try {
    using namespace projection149;
    if(argc!=2)return 2;
    const fs::path a=argv[1];
    std::istringstream catalog(read_file_text(a/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto cid=read_file_text(a/"content-id.txt");
    std::string hash,ready,path;
    std::cout<<std::setprecision(9);
    while(std::cin>>key>>hash>>ready>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::runtime_error("hash");
        const auto base=persistence::decode_game_save(bytes,cid,defs);
        auto state=base.state;
        for(int n=0;state.turn.prompt!=TurnPrompt::none;++n){
            if(n>64)throw std::runtime_error("prompt");
            acknowledge_turn_prompt(state.position,defs,state.battle,state.turn,state.battle_random);
        }
        if(sha(persistence::encode_game_save(state,base.generation,defs,base.viewport))!=ready)
            throw std::runtime_error("ready");
        try {
            (void)runtime::advance_computer_play(state,defs,AiPolicy::enhanced);
            throw std::runtime_error("missing observation");
        }catch(const Stop&){
            out("F",sha(tools::read_file(fs::path(path)))==hash);
        }
        std::cout.flush();
    }
    return std::cin.eof()?0:2;
}catch(const std::exception& e){std::cerr<<projection149::key<<' '<<e.what()<<'\n';return 1;}
