// Run one-peer conditional attempts on independent copies of the original decision.
// Stream: key SHA256 mover target follow save_path. Supply the matching catalog root as argv[1].
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_oep_internal.hpp"
#include "rules/attack_action.hpp"
#include "rules/movement_action.hpp"
#include <algorithm>
#include <set>
using namespace ew4::rules::oep_detail;
int main(int argc,char**argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tinput\tseat\tround\tmover\ttarget\tfollow\tguard\trelaxed\tif_clear\tpeer_hits\tmin_guard\tclears\tsecond_kills\tentries\tunreachable\n";
    int mover,target,follow;
    std::string key,hash,path;
    while(std::cin>>key>>hash>>mover>>target>>follow>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        auto ready=orig.state;
        std::string prompts;
        while(ready.turn.prompt!=TurnPrompt::none){
            if(prompts.size()>=64)throw std::logic_error("prompts "+key);
            prompts+=std::to_string(int(ready.turn.prompt));
            acknowledge_turn_prompt(ready.position,d,ready.battle,ready.turn,ready.battle_random);
        }
        auto g=ready;
        const int seat=g.turn.current_country;
        if(g.ai.submitted || g.battle.player_won || g.turn.prompt!=TurnPrompt::none ||
           !computer_turn(g.position,seat))throw std::logic_error("phase "+key);
        const CandidateDecision decision(seat,true);
        const auto& b=g.position;
        const auto vis=compute_theater_visibility(b,d,seat);
        const auto belief=build_theater_belief_state(b,d,g.battle,seat,vis);
        const AiSearchBounds bounds{0,0,b.grid.width,b.grid.height};
        const auto scan=scan_board_tactically(b,d,seat,bounds,vis,&belief);
        const auto tiers=classify_unit_tiers_with_scan(b,d,seat,bounds,nullptr,vis,scan);
        if(!vis.at(target)||!vis.at(mover)||!b.tiles.at(target).unit||!commands_unit(b,seat,mover))
            throw std::logic_error("actor");
        const auto path_string=[](const std::vector<int>& tiles){
            std::ostringstream out;
            for(int n:tiles)out<<n<<',';
            return tiles.empty()?std::string("-"):out.str();
        };
        const auto relaxed=query_movement(b,d,mover,{seat,false,-1,vis}).path_to(target);
        const MovementOccupancy freed{target,std::nullopt};
        const auto freed_path=query_movement(b,d,mover,{seat,true,-1,vis,
            MovementVisibilityMode::restrict_to_visible,{&freed,1}}).path_to(target);
        int hits=0,clears=0,second=0,entries=0,rejected=0;
        const int guard=b.tiles[target].unit->strength;
        int minimum=guard;
        const auto step=[&](auto& state,int src,int stop,const auto& seen){
            return execute_movement(state.position,d,seat,src,stop,state.battle,
                    state.battle_random,state.platform_random,false,&state.headquarters,seen);
        };
        const auto fire=[&](auto& state,int src,int dst){
            return execute_attack(state.position,d,{seat,src,dst,false,false},state.battle,state.headquarters,
                                     state.battle_random,state.platform_random);
        };
        const auto attempt_entry=[&](auto& state){
            if(state.battle.player_won)return;
            const auto seen=compute_theater_visibility(state.position,d,seat);
            if(!seen[target]||!seen[mover])return;
            const auto m=step(state,mover,target,seen);
            entries+=m.status==MovementStatus::applied;
            rejected+=m.status==MovementStatus::unreachable;
        };
        for(const auto& peer:tiers){
            if(peer.tile==mover||!peer.can_attack||!commands_unit(b,seat,peer.tile))continue;
            std::vector<int> stops;
            if(peer.can_move)stops=query_movement(b,d,peer.tile,{seat,true,-1,vis}).destinations;
            stops.push_back(peer.tile);
            for(int stop:stops){
                if(!attack_range_allows(b,d,peer.tile,stop,target))continue;
                auto state=ready;
                if(stop!=peer.tile&&step(state,peer.tile,stop,vis).status!=MovementStatus::applied)continue;
                if(state.battle.player_won||!state.position.tiles[stop].unit)continue;
                auto seen=compute_theater_visibility(state.position,d,seat);
                if(!seen[stop]||!seen[target])continue;
                const auto targets=attack_targets(state.position,d,stop,seen);
                if(std::ranges::find(targets,target)==targets.end())continue;
                if(fire(state,stop,target).status!=AttackStatus::applied)continue;
                ++hits;
                const auto& cell=state.position.tiles[target];
                minimum=std::min(minimum,cell.unit?cell.unit->strength:0);
                if(cell.unit)continue;
                ++clears;
                if(!follow){attempt_entry(state);continue;}
                if(state.battle.player_won||!state.position.tiles[mover].unit)continue;
                seen=compute_theater_visibility(state.position,d,seat);
                if(!seen[mover]||!seen[target])continue;
                for(int other:attack_targets(state.position,d,mover,seen)){
                    auto next=state;
                    if(fire(next,mover,other).status!=AttackStatus::applied||next.position.tiles[other].unit||
                       !next.position.tiles[mover].unit||next.position.tiles[mover].unit->movement<=0)continue;
                    ++second;
                    attempt_entry(next);
                }
            }
        }
        std::cout<<key<<'\t'<<hash<<'\t'<<seat<<'\t'<<g.battle.round<<'\t'<<mover<<'\t'<<target<<'\t'
                 <<follow<<'\t'<<guard<<'\t'<<path_string(relaxed)<<'\t'<<path_string(freed_path)
                 <<'\t'<<hits<<'\t'<<minimum<<'\t'<<clears<<'\t'<<second<<'\t'<<entries<<'\t'<<rejected<<'\n';
    }
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
