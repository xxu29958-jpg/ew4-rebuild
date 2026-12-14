// Diagnostics over archived 1805 decision states. No new campaigns.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_execution.hpp"
#include "rules/theater_joint_tree.hpp"
#include <type_traits>
#include "rules/ai_plan.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}
// Independent accounting of the existing AI policy, not used to play a command.
struct Ledger{
    int income,upkeep,cities=0,ports=0;
    int allowance()const{return std::min(160,80*cities+48*ports);}
    int room()const{return income+allowance()-upkeep;}
    Ledger(const CombatSnapshot& b,const CombatDefinitions& d,int seat)
        :income(country_income(b,d,seat).food),upkeep(country_food_consumption(b,d,seat)){
        for(auto id:b.countries.at(seat).territory_order){
            const auto& t=b.tiles.at(id);
            if(t.active&&t.construction&&t.construction->facility==1){
                if(t.construction->type==0)++cities;else ++ports;
            }
        }
    }
};
}
int main(int argc,char**argv)try{
    require(argc>=3,"assets archive...");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    int n=0,lo=9999,hi=0;
    for(auto& army:d.armies)if(army.category!=ArmyCategory::fort){
        ++n;
        lo=std::min(lo,army.consumption);hi=std::max(hi,army.consumption);
    }
    std::cerr<<"Catalog (non-forts): "<<n<<" min "<<lo<<" max "<<hi<<'\n';
    std::cout<<"file\tround\tseat\tcountry\tstarted\tai\tincome\tupkeep\tcity_markets\tport_markets\troom\tfood\tmoney\tindustry\n";
    for(int a=2;a<argc;++a){
        const fs::path path=argv[a];
        const auto bytes=tools::read_file(path);
        const auto save=persistence::decode_game_save(bytes,id,d);
        const auto& w=save.state;
        const auto& b=w.position;
        const bool terminal=w.battle.player_won.has_value();
        require(save.format_version==29 && (terminal||!w.ai.submitted),"archive type");
        for(const auto& [seat,c]:b.countries){
            if(terminal?(!c.ai_controlled||country_is_defeated(b,seat)):seat!=w.turn.current_country)continue;
            const Ledger x(b,d,seat);
            const auto label=terminal?path.parent_path().filename():path.stem();
            std::cout<<label.string()<<'\t'<<w.battle.round<<'\t'<<seat<<'\t'<<c.name
                     <<'\t'<<c.turn_started<<'\t'<<c.ai_controlled<<'\t'<<x.income<<'\t'<<x.upkeep<<'\t'<<x.cities
                     <<'\t'<<x.ports<<'\t'<<x.room()<<'\t'<<c.resources.food<<'\t'<<c.resources.money<<'\t'
                     <<c.resources.industry<<'\n';
        }
        require(persistence::encode_game_save(w,save.generation,d,save.viewport)==bytes,"roundtrip");
    }
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
