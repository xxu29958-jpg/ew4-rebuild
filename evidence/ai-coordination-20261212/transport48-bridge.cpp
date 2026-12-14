// Read existing 1805 decision copies. Compare the changes visible to the actual decision maker.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_production.hpp"
#include "rules/card_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/ai_candidate.hpp"
#include <iostream>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
namespace fs=std::filesystem;
using namespace ew4;
using namespace ew4::rules;
std::string text(const fs::path& path){
    const auto bytes=tools::read_file(path);
    return std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size());
}
int main(int argc, char **argv) try {
    if(argc<4) return 2;
    const fs::path assets=argv[1];
    std::istringstream in(text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(in).definitions;
    const auto id=text(assets/"content-id.txt");
    auto load=[&](const fs::path& x){return persistence::decode_game_save(tools::read_file(x),id,d).state;};
    const auto china=load(argv[2]);
    const auto& b=china.position;
    constexpr int source=12071;
    if(china.turn.current_country!=11 || b.tiles.at(source).unit.value().identity!=82)return 3;
    const int s=card_sector(b,46,source);
    const auto f=sector_funds(b,11,s);
    const auto c=card_cost(d,46,&b.tiles.at(source));
    std::cout<<"payer\t"<<s<<'\t'<<b.countries.at(11).resources.money<<'\t'<<f.money<<'\t'<<f.industry
             <<'\t'<<c.money<<'\t'<<c.industry<<'\t'<<can_place_card(b,d,11,46,source)<<'\t'<<can_play_card(b,d,11,46,source)
             <<'\t'<<ai_production_availability(b,d,11).transport<<'\n';
    if(argc>=5) {
        auto before=load(argv[3]);
        const auto after=load(argv[4]);
        auto& a=before.position;
        const auto& z=after.position;
        if(before.turn.current_country!=21||after.turn.current_country!=21)return 4;
        const auto v0=compute_theater_visibility(a,d,21),v1=compute_theater_visibility(z,d,21);
        std::cout<<"same\t"<<(a==z)<<'\t'<<(v0==v1)<<'\t'<<(a.diplomacy==z.diplomacy)<<'\t'
                 <<(before.turn==after.turn)<<'\t'<<(before.battle_random.state()==after.battle_random.state())
                 <<'\t'<<(before.strategy_random.state()==after.strategy_random.state())<<'\t'
                 <<(before.platform_random.state()==after.platform_random.state())<<'\n';
        for(const auto&[seat,ctr]:a.countries) if(ctr!=z.countries.at(seat))std::cout<<"country\t"<<seat<<'\n';
        for(int i=0;i<int(a.tiles.size());++i) {
            auto& t=a.tiles.at(i);
            const auto& u=z.tiles.at(i);
            if(t==u)continue;
            std::cout<<"tile\t"<<i<<'\t'<<int(v0.at(i))<<'\t'<<int(v1.at(i))<<'\t'<<t.country.value_or(-1)
                     <<'\t'<<u.country.value_or(-1)<<'\t'<<(t.unit?t.unit->identity:0)<<'\t'<<(u.unit?u.unit->identity:0);
            auto same=t;
            same.unit=u.unit;
            std::cout<<'\t'<<(same==u)<<'\n';
            t.unit=u.unit;
        }
        std::cout<<"same_if_units_equal\t"<<(a==z)<<'\t'<<(before==after)<<'\n';
    }
    for(int n=5;n<argc;++n){
        const auto end=load(argv[n]);
        for(int i:{7015,6797,7230,7229,7231}){
            const auto& t=end.position.tiles.at(i);
            std::cout<<"end\t"<<n-5<<'\t'<<i<<'\t'<<t.country.value_or(-1)<<'\t'<<t.guest_country.value_or(-1)
                     <<'\t'<<(t.unit?t.unit->identity:0)<<'\t'<<(t.unit?t.unit->strength:0)<<'\n';
        }
    }
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
