// Read final ledgers only. These snapshots do not establish the earlier payment state.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/card_action.hpp"
#include <iostream>
#include <sstream>
#include <filesystem>
#include <string>
#include <optional>
namespace fs=std::filesystem;
using namespace ew4;
using namespace ew4::rules;
std::string read_text(const fs::path& path) {
    const auto bytes = tools::read_file(path);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
int main(int argc,char **argv) try {
    if(argc!=3)return 2;
    const fs::path catalog=argv[1], files=argv[2];
    std::istringstream catalog_data(read_text(catalog/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog_data).definitions;
    const auto id=read_text(catalog/"content-id.txt");
    int round, tick, seat, tile, paid, last=-1;
    std::uint32_t uid;
    std::optional<runtime::GameState> g;
    std::cout<<"round\ttick\tseat\tunit\tdst\tpaid\tstill_here\tsector\tcash\tindustry\tprice\tcost_industry\ttransport\towner\n";
    while(std::cin>>round>>tick>>seat>>uid>>tile>>paid) {
        if(round!=last) {
            const auto src=files/("r"+std::to_string(round)+".ew4save");
            g=persistence::decode_game_save(tools::read_file(src),id,defs).state;
            if(g->battle.round!=round+1) return 4;
            last=round;
        }
        const auto& b=g->position;
        const auto& t=b.tiles.at(tile);
        const bool here=t.unit && t.unit->identity==uid;
        const int sector=here ? card_sector(b,46,tile):-1;
        const auto funds=sector_funds(b,seat,sector);
        const auto cost=card_cost(defs,46,&t);
        std::cout<<round<<'\t'<<tick<<'\t'<<seat<<'\t'<<uid<<'\t'<<tile<<'\t'<<paid<<'\t'<<here
                 <<'\t'<<sector<<'\t'<<funds.money<<'\t'<<funds.industry<<'\t'<<cost.money<<'\t'
                 <<cost.industry<<'\t'<<(here?int(t.unit->transported):-1)<<'\t'<<t.force_country().value_or(-1)<<'\n';
    }
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
