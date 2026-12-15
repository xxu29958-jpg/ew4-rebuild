// Settlement probes. Input-only, one private copy per offer. No extra money or permission.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_garrison.hpp"
#include "rules/card_action.hpp"
#include "rules/movement.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/unit_turn.hpp"

namespace {
using namespace ew4::rules::theater_search;
void require(bool x,const char* why) {
    if(!x)throw std::runtime_error(why);
}

template<class T>
bool move(T& state,const CombatDefinitions& defs,int seat,int src,int dst) {
    const auto& b=state.position;
    const auto& u=b.tiles.at(src).unit;
    if(!u || !commands_unit(b,seat,src) || u->movement<=0 || u->behavior<0 || u->behavior>2 || u->morale==-3)
        return false;
    auto v=compute_theater_visibility(b,defs,seat);
    const auto m=query_movement(b,defs,src,{seat,true,-1,v,MovementVisibilityMode::restrict_to_visible});
    if(std::ranges::find(m.destinations,dst)==m.destinations.end())return false;
    const auto id=u->identity;
    const auto result=execute_movement(state.position,defs,seat,src,dst,state.battle,
                                       state.battle_random,state.platform_random,false,&state.headquarters,v);
    require(int(result.status)==0 && at(state.position,defs,dst).id==id,"move rejected");
    return true;
}

// Independent capability experiment. Hold all other orders, claims, income and calendar fixed.
// Refresh only the probed unit ON ITS OWN COPY before checking its next possible movement.
// No intervening actions simulated. This is not the next turn, and is never saved as history.
template<class T>
void paths(const T& state,const CombatDefinitions& defs,int t) {
    const auto& b=state.position;
    const int seat=state.turn.current_country;
    const auto v=compute_theater_visibility(b,defs,seat);
    const auto sign=random_state(state);
    ReachabilityCache paths(b,defs,v,JointSearchConfig{}.reserve_reach_turns);
    for(int s:formation_tiles(b,seat)){
        const auto& origin=b.tiles.at(s);
        if(!origin.unit || !commands_unit(b,seat,s))continue;
        const auto actor=at(b,defs,s);
        const auto where=query_movement(b,defs,s,{seat,true,-1,v,MovementVisibilityMode::restrict_to_visible});
        std::cout<<"U\t"<<s<<'\t'<<actor.id<<'\t'<<b.grid.distance(s,t)<<'\t'
            <<(origin.construction?int(origin.construction->type):-1)<<'\t'
            <<city_entry_threatened(b,defs,s,v)<<'\t'<<reserve_ai_garrison(b,defs,s,true,v)<<'\t'
            <<paths.reserve_arrival_turns(s,t)<<'\t'<<where.destinations.size()<<'\n';
        auto options=where.destinations;
        options.push_back(s); // Delayed movement control. No move is sent for this option.
        for(int middle:options){
            auto sample=state;
            if(middle!=s)require(move(sample,defs,seat,s,middle),"first jump rejected");
            const auto& mid=sample.position.tiles.at(middle);
            require(mid.unit && mid.unit->identity==actor.id,"lost unit");
            const bool guarded=reserve_ai_garrison(sample.position,defs,middle,true,
                                                   compute_theater_visibility(sample.position,defs,seat));
            begin_unit_turn(*sample.position.tiles.at(middle).unit,defs,sample.position.countries.at(seat),
                            state.battle.round+1);
            const bool can=middle!=t && move(sample,defs,seat,middle,t);
            std::cout<<"P\t"<<actor.id<<'\t'<<middle<<'\t'<<b.grid.distance(middle,t)<<'\t'<<guarded
                     <<'\t'<<can<<'\t'<<(sign==random_state(sample))<<'\n';
        }
    }
    for(int n:b.grid.neighbors(t)){
        if(n<0 || !is_tile_directly_visible(b,v,n))continue;
        const auto x=at(b,defs,n);
        if(x.owner<0 || !countries_hostile(b,seat,x.owner))continue;
        const auto u=b.tiles.at(n).unit;
        for(int refresh:{0,1}){
            auto sample=state;
            if(refresh)begin_unit_turn(*sample.position.tiles[n].unit,defs,sample.position.countries.at(x.owner),
                                      state.battle.round+1);
            bool ok=move(sample,defs,x.owner,n,t);
            std::cout<<"E\t"<<x.owner<<'\t'<<x.id<<'\t'<<n<<'\t'<<u->movement<<'\t'<<u->behavior<<'\t'
                     <<refresh<<'\t'<<ok<<'\t'<<sample.position.tiles[t].country.value_or(-1)<<'\n';
        }
    }
    require(sign==random_state(state),"shared randomness");
}
} // namespace

int main(int argc,char**argv)try{
    if(argc!=2)return 2;
    const fs::path a=argv[1];
    std::istringstream catalog(read_file_text(a/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto cid=read_file_text(a/"content-id.txt");
    std::string key,hash,ready,path;
    int t,extra;
    while(std::cin>>key>>t>>extra>>hash>>ready>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        require(sha(bytes)==hash,"source");
        const auto base=persistence::decode_game_save(bytes,cid,defs);
        auto state=base.state;
        const auto check=[&]{return sha(persistence::encode_game_save(state,base.generation,defs,base.viewport));};
        for(int step=0;state.turn.prompt!=TurnPrompt::none;++step){
            require(step<64,"loop");
            acknowledge_turn_prompt(state.position,defs,state.battle,state.turn,state.battle_random);
        }
        require(check()==ready,"ready");
        const auto& b=state.position;
        const auto& cell=b.tiles.at(t);
        const int seat=state.turn.current_country;
        const CandidateDecision scope(seat,candidate_theater_policy(b,state.battle,AiPolicy::enhanced));
        const auto v=compute_theater_visibility(b,defs,seat);
        const auto& n=b.countries.at(seat);
        const int sec=site_sector(b,t);
        const auto money=sector_funds(b,seat,sec);
        require(cell.country==seat && is_tile_directly_visible(b,v,t) && !cell.unit && cell.construction,"not empty");
        std::cout<<"I\t"<<key<<'\t'<<t<<'\t'<<seat<<'\t'<<sec<<'\t'<<money.money<<'\t'<<money.industry
                 <<'\t'<<n.resources.money<<'\t'<<n.resources.industry<<'\t'<<n.resources.food<<'\n';
        for(const auto& [id,c]:defs.cards){
            if(c.kind!=CardKind::recruit || !can_place_card(b,defs,seat,id,t))continue;
            const auto price=card_cost(defs,id,&cell);
            const bool affordable=can_afford_card(n,defs,id,&cell);
            const bool playable=can_play_card(b,defs,seat,id,t);
            const auto quote=quote_recruit(b,defs,seat,id,t);
            require(playable==bool(quote),"quote");
            int paid=0;
            if(quote){
                auto copy=b;
                const auto result=execute_card_purchase(copy,defs,seat,id,t);
                const auto after=sector_funds(copy,seat,sec);
                require(result.purchased && result.recruited && result.cost==quote->price &&
                    quote->price==price && copy.tiles[t].unit && copy.tiles[t].force_country()==seat &&
                    copy.countries.at(seat).resources==balance_after_card(n.resources,id,price) &&
                    after.money==money.money-price.money && after.industry==money.industry-price.industry,"debit");
                paid=1;
            }
            std::cout<<"C\t"<<id<<'\t'<<price.money<<'\t'<<price.industry<<'\t'<<affordable<<'\t'<<playable
                     <<'\t'<<paid<<'\n';
        }
        if(extra)paths(state,defs,t);
        require(check()==ready && sha(tools::read_file(fs::path(path)))==hash,"leak");
        std::cout<<"F\t"<<key<<'\t'<<t<<'\n';
    }
    return std::cin.eof()?0:2;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
