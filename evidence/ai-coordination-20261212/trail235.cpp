// Counterfactual movement only. Execute each entire ordered route once on
// a separate copy. Omit combat, economy and any other turn activity.
#define main test52_not_run
#include "parents52-capture.cpp"
#undef main
#include "rules/field_supply.hpp"
#include "rules/movement_action.hpp"
#include "rules/unit_turn.hpp"

int main(int argc,char** argv)try {
    if(argc!=3)return 2;
    const fs::path assets=argv[1], folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"ordinal\tseat\tmoves\tapplied\ttrail\tchanges\tsupply\treset\n";
    std::string filename,digest;
    int count,ordinal,site;
    std::uint64_t unit;
    while(std::cin>>ordinal>>filename>>digest>>unit>>site>>count) {
        const auto bytes=tools::read_file(folder/filename);
        if(sha(bytes)!=digest)throw std::logic_error("state changed");
        auto g=persistence::decode_game_save(bytes,cid,defs).state;
        const int seat=g.turn.current_country;
        auto& b=g.position;
        CandidateDecision trial(seat,true);
        int applied=0;
        std::ostringstream trail,changes;
        for(int i=0;i<count;++i){
            int from,to;
            if(!(std::cin>>from>>to))return 3;
            if(applied<i)continue;
            if(!commands_unit(b,seat,from))continue;
            const auto sight=compute_theater_visibility(b,defs,seat);
            auto result=execute_movement(b,defs,seat,from,to,g.battle,g.battle_random,g.platform_random,
                                         false,&g.headquarters,sight);
            if(result.status!=MovementStatus::applied)continue;
            ++applied;
            for(int v:result.path)trail<<v<<',';
            trail<<'|';
            for(auto change:result.territory_changes)changes<<change.tile<<',';
            changes<<'|';
        }
        int cost=-2,reset=-1;
        if(applied==count){
            settle_theater_support(b,defs,seat);
            const auto& u=b.tiles.at(site).unit.value();
            if(unit!=u.identity)throw std::logic_error("wrong formation");
            cost=u.supply_cost;
            reset=refreshed_movement(u,defs);
        }
        std::cout<<ordinal<<'\t'<<seat<<'\t'<<count<<'\t'<<applied<<'\t'<<trail.str()<<'\t'
                 <<changes.str()<<'\t'<<cost<<'\t'<<reset<<'\n';
    }
    return std::cin.eof()?0:1;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
