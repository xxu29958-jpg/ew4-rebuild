// One original state per group. Counterfactual movements are always separate copies.
// No activation, change to permissions, turn refresh or modification of the input.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_candidate.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/movement.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_diplomacy.hpp"
int main(int argc,char** argv) try {
    using namespace ew4::rules::theater_joint_detail;
    using namespace ew4::rules::theater_search;
    if(argc!=2)return 2;
    const fs::path a=argv[1];
    std::istringstream catalog(read_file_text(a/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto cid=read_file_text(a/"content-id.txt");
    std::string key,hash,path;
    int t;
    while(std::cin>>key>>t>>hash>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("wrong save");
        const auto base=persistence::decode_game_save(bytes,cid,defs);
        auto state=base.state;
        while(state.turn.prompt!=TurnPrompt::none)
            acknowledge_turn_prompt(state.position,defs,state.battle,state.turn,state.battle_random);
        const auto& b=state.position;
        const int seat=state.turn.current_country;
        const CandidateDecision scope(seat,candidate_theater_policy(b,state.battle,AiPolicy::enhanced));
        auto v=compute_theater_visibility(b,defs,seat);
        const auto& cell=b.tiles.at(t);
        const auto& trial=defs.ai_ablation.operator_trial;
        auto relief=relieve_besieged_city(b,defs,seat,t,state.bounds,0,v);
        auto guard=assign_city_guard(b,defs,seat,t,true,0,v);
        auto funds=sector_funds(b,seat,site_sector(b,t));
        std::cout<<"G\t"<<key<<'\t'<<t<<'\t'<<seat<<'\t'<<cell.country.value_or(-1)<<'\t'
            <<site_sector(b,t)<<'\t'<<int(v.at(t))<<'\t'<<int(cell.terrain_id)<<'\t'
            <<(cell.construction?int(cell.construction->type):-1)<<'\t'<<(cell.construction?cell.construction->level:-1)
            <<'\t'<<objective_value(cell)<<'\t'<<is_target_known_non_hostile(b,seat,v,t)
            <<'\t'<<city_entry_threatened(b,defs,t,v)<<'\t'<<threatened_objective(b,defs,seat,t,true,v)
            <<'\t'<<guard.holder<<'\t'<<guard.relief<<'\t'<<(relief?relief->source:-1)
            <<'\t'<<trial.coord_handoff(seat)<<'\t'<<trial.coord_pre_oep_non_emerg_relief(seat)
            <<'\t'<<funds.money<<'\t'<<funds.industry<<'\n';
        for(int n:b.grid.neighbors(t)){
            if(n<0 || !is_tile_directly_visible(b,v,n))continue;
            const auto z=at(b,defs,n);
            if(z.owner>=0 && countries_hostile(b,seat,z.owner))
                std::cout<<"E\t"<<key<<'\t'<<t<<'\t'<<n<<'\t'<<z.owner<<'\t'<<z.id<<'\t'<<z.category<<'\t'<<z.hp<<'\n';
        }
        for(int tile:formation_tiles(b,seat)){
            const auto& unit=b.tiles.at(tile).unit;
            if(!unit || !commands_unit(b,seat,tile) || tile==t || b.grid.distance(tile,t)>12)continue;
            const auto m=query_movement(b,defs,tile,{seat,true,-1,v,MovementVisibilityMode::restrict_to_visible});
            const bool direct=std::ranges::find(m.destinations,t)!=m.destinations.end();
            auto explicit_order=relieve_besieged_city(b,defs,seat,t,state.bounds,unit->identity,v);
            int status=-1;
            if(direct && !cell.unit && unit->behavior>=0 && unit->behavior<=2 && unit->morale!=-3 && unit->movement>0){
                auto copy=state;
                const auto moved=execute_movement(copy.position,defs,seat,tile,t,copy.battle,
                    copy.battle_random,copy.platform_random,false,&copy.headquarters,v);
                status=int(moved.status);
                if(status==0 && at(copy.position,defs,t).id!=unit->identity)
                    throw std::logic_error("arrival mismatch");
            }
            std::cout<<"U\t"<<key<<'\t'<<t<<'\t'<<unit->identity<<'\t'<<tile<<'\t'
                <<unit->command_sector<<'\t'<<unit->movement<<'\t'<<unit->morale<<'\t'<<unit->behavior<<'\t'
                <<unit->strength<<'\t'<<unit->maximum_strength<<'\t'<<reserve_ai_garrison(b,defs,tile,true,v)<<'\t'
                <<b.grid.distance(tile,t)<<'\t'<<m.destinations.size()<<'\t'<<direct<<'\t'<<status<<'\t'
                <<(explicit_order?explicit_order->source:-1)<<'\t'<<int(defs.armies.at(unit->definition_index).category)<<'\n';
        }
        if(sha(tools::read_file(fs::path(path)))!=hash)throw std::logic_error("input changed");
    }
    return std::cin.eof()?0:2;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
