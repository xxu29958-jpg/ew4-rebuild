// Read original formations only. No planning, forecasts, movement or orders.
#define main other52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
using namespace ew4::rules::theater_joint_detail;

int main(int argc,char**argv) try {
    if(argc!=3)return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::ofstream out(argv[2]);
    std::string key,hash,path;
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        auto g=persistence::decode_game_save(bytes,cid,d).state;
        while(g.turn.prompt!=TurnPrompt::none)
            acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
        const int seat=g.turn.current_country;
        const auto& b=g.position;
        for(int tile : territory_and_posts(b,seat)){
            const auto& cell=b.tiles.at(tile);
            if(!cell.unit||cell.force_country()!=seat)continue;
            const auto& u=*cell.unit;
            const auto& a=d.armies.at(u.definition_index);
            out<<key<<'\t'<<seat<<'\t'<<resolve_unit_sector(b,tile,u)<<'\t'<<u.identity<<'\t'<<tile
               <<'\t'<<u.strength<<'\t'<<int(a.category!=ArmyCategory::fort)
               <<'\t'<<int((a.category!=ArmyCategory::navy&&a.category!=ArmyCategory::fort)||u.transported)
               <<'\t'<<a.movement<<'\n';
        }
    }
    return out?0:1;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
