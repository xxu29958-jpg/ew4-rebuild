// Cost of reaching a possible endpoint, before any action. The last
// column is a privileged offline diagnostic only, never an OEP input.
#define main test52_not_run
#include "parents52-capture.cpp"
#undef main
#include "rules/field_supply.hpp"
#include "rules/supply_travel.hpp"
#include <queue>

namespace {
using namespace ew4::rules;
using Board=CombatSnapshot;
std::vector<int> optimistic(const Board& b,const CombatDefinitions& defs,int seat,
                             std::span<const std::uint8_t> vis,int mode){
    // 0 all crossings and no screens; 1 fixed non-claimable borders;
    // 2 current public crossings with visible disruption and screening;
    // 3 full unchanged board only, including unobserved events.
    constexpr int maximum=theater_sea_supply_limit;
    const int count=b.grid.tile_count();
    std::vector<int> d(count,maximum+1),price(count,-1);
    std::vector<bool> blocked(count),screen(count);
    for(int x=0;x<count;++x){
        const auto& t=b.tiles[x];
        const bool sea=t.terrain_id==1;
        const bool seen=is_tile_directly_visible(b,vis,x)||mode==3;
        const auto host=(seen||!sea||t.construction)?t.country:std::nullopt;
        if(mode>=2 && seen && t.unit && tile_hostile_to(b,seat,t) && supply::screens(t,defs))
            for(int id:b.grid.neighbors(x)) if(id>=0&&(b.tiles[id].terrain_id==1)==sea) screen[id]=true;
        const bool border=host&&!countries_can_pass(b,seat,*host);
        blocked[x]=!t.active || (mode>=2 && ((seen&&t.fire>0)||border)) ||
                (mode==1&&border&&!sea&&uses_theater_diplomacy(b)&&!countries_hostile(b,seat,*host));
        if(!host||(*host!=seat&&!countries_share_supply_port(b,seat,*host)))continue;
        if(supply::working_hub(t,b.dynamic_battlefield,seen))price[x]=*host==seat?0:1;
    }
    using Pair=std::pair<int,int>;
    std::priority_queue<Pair,std::vector<Pair>,std::greater<Pair>> heap;
    for(int x=0;x<count;++x)if(price[x]>=0) {
        d[x]=price[x];
        heap.emplace(d[x],x);
    }
    while(!heap.empty()){
        auto [cost,id]=heap.top();heap.pop();
        if(d[id]!=cost)continue;
        const auto& a=b.tiles[id];
        const auto adjacent=b.grid.neighbors(id);
        for(int e=0;e<6;++e){
            const int dest=adjacent[e];
            if(dest<0 || blocked[dest]) continue;
            const auto& t=b.tiles[dest];
            if(!supply::permits_crossing(b,seat,a,t,e)){
                if(mode>=2 || (a.terrain_id==1)==(t.terrain_id==1))continue;
                const auto& port=t.terrain_id==1?t:a;
                if(!port.construction||port.construction->type!=3)continue;
                if((t.terrain_id==1 && (t.sea_blocked_edges&(1u<<((e+3)%6))))||
                    (a.terrain_id==1 && (a.sea_blocked_edges&(1u<<e))))continue;
            }
            int added=supply::step(a,t,e,screen[dest],false);
            const int limit=t.terrain_id==1?maximum:theater_land_supply_limit;
            if(cost+added<=limit && cost+added<d[dest]){
                d[dest]=cost+added;
                heap.emplace(d[dest],dest);
            }
        }
    }
    for(int& cost:d)if(cost>maximum)cost=-1;
    return d;
}
}
int main(int argc,char**argv)try{
    if(argc!=3)return 2;
    const fs::path assets=argv[1], folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tsite\tgeometry\tneutral\tbefore\tfull\n";
    std::string key,filename,digest;
    int n;
    while(std::cin>>key>>filename>>digest>>n){
        const auto bytes=tools::read_file(folder/filename);
        if(sha(bytes)!=digest)throw std::logic_error("state changed");
        const auto saved=persistence::decode_game_save(bytes,cid,defs);
        const int seat=saved.state.turn.current_country;
        const auto& b=saved.state.position;
        CandidateDecision trial(seat,true);
        const auto vis=compute_theater_visibility(b,defs,seat);
        std::vector<std::vector<int>> tables;
        for(int i=0;i<4;++i)tables.push_back(optimistic(b,defs,seat,vis,i));
        auto check=b;
        settle_theater_support(check,defs,seat);
        for(int i=0;i<b.grid.tile_count();++i){
            const auto& t=check.tiles[i];
            if(t.unit&&t.force_country()==seat&&t.unit->supply_cost!=tables.back()[i])
                throw std::logic_error("root oracle drift "+key);
        }
        for(int i=0;i<n;++i){
            int x;
            if(!(std::cin>>x))return 3;
            std::cout<<key<<'\t'<<x;
            for(const auto& table:tables)std::cout<<'\t'<<table.at(x);
            std::cout<<'\n';
        }
    }
    return std::cin.eof()?0:2;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
