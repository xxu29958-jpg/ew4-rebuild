// Read the pre-review board only. Independent quotes, not reproduced historical decisions.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_tactics.hpp"
#include "rules/card_action.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace ew4;
using namespace ew4::rules;
namespace fs=std::filesystem;
std::string text_file(const fs::path& path) {
    const auto bytes=tools::read_file(path);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
template<typename... Args> void print(Args... values) {
    int n=0;
    ((std::cout<<(n++?"\t":"")<<values),...);
    std::cout<<"\n";
}
int main(int argc,char** argv) try {
    if(argc!=3)return 2;
    const fs::path assets=argv[1];
    std::istringstream file(text_file(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=text_file(assets/"content-id.txt");
    std::string key,arm;
    int who,src,t,c;
    print("key","arm","seat","card","src","dst","sector","country","site","owner","id","hp","threat_src",
          "threat_dst","nearest_enemy","range","before_move","price","industry","food","legal","applied",
          "recruit","after_id","after_hp","after_movement","after_attack_blocked","cash_delta","industry_delta",
          "food_delta","claimed","exposed","lost");
    while(std::cin>>key>>arm>>who>>c>>src>>t) {
        const auto bytes=tools::read_file(fs::path(argv[2])/(key+".ew4save"));
        const auto read=persistence::decode_game_save(bytes,cid,d);
        const auto& g=read.state;
        const auto& b=g.position;
        if(read.format_version!=29 || who!=g.turn.current_country)throw std::logic_error("not a pre-review cut");
        const CandidateDecision scope(who,true);
        const auto v=compute_theater_visibility(b,d,who);
        const auto& first=b.tiles.at(src);
        const auto& z=b.tiles.at(t);
        if(!is_tile_directly_visible(b,v,t)||!is_tile_directly_visible(b,v,src))throw std::logic_error("unseen");
        int dist=-1,enemy=-1;
        for(int i=0;i<b.grid.tile_count();i++) {
            if(!is_tile_directly_visible(b,v,i))continue;
            const auto& cell=b.tiles.at(i);
            if(!cell.unit || !cell.force_country()||!countries_hostile(b,who,*cell.force_country()))continue;
            const int r=b.grid.distance(t,i);
            if(dist<0 || r<dist){dist=r;enemy=i;}
        }
        auto alt=g;
        auto& a=alt.position;
        int claimed=0;
        bool legal=false,applied=false,recruit=false;
        ResourceAmounts price{};
        if(c<0) {
            const auto moves=query_movement(b,d,src,{who,true,-1,v,MovementVisibilityMode::restrict_to_visible});
            legal=std::ranges::find(moves.destinations,t)!=moves.destinations.end();
            if(legal){
                const auto result=execute_movement(a,d,who,src,t,alt.battle,alt.battle_random,
                                                   alt.platform_random,false,&alt.headquarters,v);
                applied=result.status==MovementStatus::applied;
                claimed=int(result.territory_changes.size());
            }
        } else {
            price=card_cost(d,c,&z);
            legal=can_play_card(b,d,who,c,t);
            if(legal){
                const auto r=execute_card_purchase(a,d,who,c,t);
                applied=r.purchased;
                recruit=r.recruited;
            }
        }
        const auto& end=a.tiles.at(t);
        const auto& base=b.countries.at(who).resources;
        const auto& now=a.countries.at(who).resources;
        const auto changed=compute_theater_visibility(a,d,who);
        int added=0,lost=0;
        for(std::size_t i=0;i<v.size();++i){added+=!v[i] && changed[i];lost+=v[i] && !changed[i];}
        print(key,arm,who,c,src,t,int(b.geographic_sectors.at(t)),z.country.value_or(-1),
              z.construction?z.construction->type:-1,first.force_country().value_or(-1),
              first.unit?first.unit->identity:0,first.unit?first.unit->strength:-1,
              ai_nearby_threat(b,d,src,g.bounds,v),ai_nearby_threat(b,d,t,g.bounds,v),enemy,dist,
              first.unit?first.unit->movement:-1,price.money,price.industry,price.food,legal,applied,
              recruit,end.unit?end.unit->identity:0,end.unit?end.unit->strength:-1,
              end.unit?end.unit->movement:-1,end.unit?int(end.unit->attack_blocked):-1,
              now.money-base.money,now.industry-base.industry,now.food-base.food,claimed,added,lost);
        if(persistence::encode_game_save(g,read.generation,d,read.viewport)!=bytes)throw std::logic_error("source mutated");
    }
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
