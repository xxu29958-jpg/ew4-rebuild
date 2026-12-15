// Read-only after-action check. No controller, world transition or random draw.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/card_action.hpp"
#include "rules/ai_allegiance.hpp"
#include <algorithm>
#include <ranges>
namespace {
int item;
void require188(bool ok) {
    if(!ok)throw std::logic_error("unbound evidence #"+std::to_string(item));
}
template<class... T>void row188(char kind,const T&... t){
    std::cout<<kind<<'\t'<<item;
    ((std::cout<<'\t'<<t),...);
    std::cout<<'\n';
}
}
int main(int argc,char** argv)try{
    if(argc!=2)return 2;
    const fs::path root=argv[1];
    std::istringstream stream(read_file_text(root/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(stream).definitions;
    const auto cid=read_file_text(root/"content-id.txt");
    auto load=[&](){
        std::string hash,path;
        require188(bool(std::cin>>hash>>std::ws) && bool(std::getline(std::cin,path)));
        auto data=tools::read_file(fs::path(path));
        require188(sha(data)==hash);
        return persistence::decode_game_save(data,cid,defs);
    };
    int owner,count;
    while(std::cin>>item>>owner>>count){
        const auto before=load();
        const auto after=load();
        const auto& a=before.state.position;
        const auto& b=after.state.position;
        require188(a.city_industry && b.city_industry && before.state.turn.current_country==owner &&
                   a.geographic_sectors==b.geographic_sectors);
        auto who=[&](const CombatSnapshot& s,std::uint64_t uid) {
            for(int p:formation_tiles(s,owner))if(s.tiles[p].unit->identity==uid)return p;
            return -1;
        };
        for(int j=0;j<count;++j) {
            int idx,cmd,card,dst;
            std::uint64_t uid;
            require188(bool(std::cin>>idx>>cmd>>dst>>card>>uid));
            require188(cmd==4 || cmd==13 || cmd==15);
            int sector=site_sector(a,dst);
            if(cmd==4 && uid && card!=44){
                const int actor=who(a,uid);
                require188(actor>=0);
                sector=card_sector(a,card,actor);
            }
            require188(sector>=0);
            row188('C',idx,sector);
        }
        for(int t:formation_tiles(b,owner)){
            const auto& u=*b.tiles[t].unit;
            if(u.industrial_replacements>0)
                row188('W',u.identity,u.command_sector,u.industrial_replacements,u.supply_cost);
        }
        require188(std::ranges::equal(a.diplomatic_events,
            b.diplomatic_events|std::views::take(a.diplomatic_events.size())));
        for(std::size_t j=a.diplomatic_events.size();j<b.diplomatic_events.size();++j){
            const auto& e=b.diplomatic_events[j];
            if((e.actor_a==owner||e.actor_b==owner)&&e.aid_transferred!=ResourceAmounts{})
                row188('G',e.actor_a,e.actor_b,e.aid_transferred.money,e.aid_transferred.industry,e.aid_transferred.food);
        }
        const auto& country=b.countries.at(owner);
        const auto r=country.resources;
        row188('B',r.money,r.industry,r.food,after.state.turn.current_country,
            a.player_sector,commands_sector(a,owner,a.player_sector),country.support_sector);
        for(const auto& [sector,amount]:country.sector_budgets)
            row188('L',sector,amount.money,amount.industry);
        for(const auto& [sector,d]:country.theater_directives)
            row188('D',sector,d.priority,d.budget_floor.money,d.budget_floor.industry,d.budget_floor.food);
    }
    return std::cin.eof()&&std::cout?0:1;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
