// Direct sight at independently recorded boundaries. Never inspect a hidden occupant.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_belief.hpp"
#include "rules/ai_allegiance.hpp"

int main(int argc,char** argv) try {
    if (argc!=2) return 2;
    const fs::path src=argv[1];
    std::istringstream catalog(read_file_text(src/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto cid=read_file_text(src/"content-id.txt");
    std::string key, hash, path;
    int slot, seat;
    while (std::cin>>key>>slot>>seat>>hash>>std::ws && std::getline(std::cin,path)) {
        const auto bytes=tools::read_file(fs::path(path));
        if (sha(bytes)!=hash) return 3;
        const auto game=persistence::decode_game_save(bytes,cid,defs);
        const auto& b=game.state.position;
        const auto sight=compute_theater_visibility(b,defs,seat);
        const auto& known=b.countries.at(seat).observed_contacts;
        std::cout<<key<<'\t'<<slot<<'\t'<<hash<<'\t'<<b.grid.tile_count()<<'\t';
        for (int i=0;i<b.grid.tile_count();++i) {
            if (!is_tile_directly_visible(b,sight,i) || !b.tiles.at(i).active) continue;
            std::cout<<i<<',';
        }
        std::cout<<'\t';
        for (int i=0;i<b.grid.tile_count();++i) {
            if (!is_tile_directly_visible(b,sight,i) || !b.tiles.at(i).active) continue;
            const auto occupant=at(b,defs,i);
            if(occupant.id && occupant.owner>=0 && countries_hostile(b,seat,occupant.owner))
                std::cout<<occupant.id<<':'<<i<<':'<<occupant.owner<<':'<<occupant.hp<<',';
        }
        std::cout<<'\t';
        for (const auto& entry : known) std::cout<<entry.first<<',';
        std::cout<<'\n';
    }
    return std::cin.eof()&&std::cout?0:4;
} catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
