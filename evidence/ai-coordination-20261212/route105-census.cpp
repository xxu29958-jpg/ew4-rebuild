// Scan possible openings at the original seat, without choosing one or committing.
// Stream: key SHA256 save_path. Supply the matching catalog root as argv[1].
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_oep_internal.hpp"
#include <algorithm>
#include <set>
using namespace ew4::rules::oep_detail;
int main(int argc,char**argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tinput\tseat\tanchors\tprimary\tfollow\tprimary_blocked\tfollow_blocked\tprimary_detour\tfollow_detour\tother\n";
    std::string key,hash,path;
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)){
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
        int anchors=0,other=0;
        std::set<std::tuple<int,int,int>> offered;
        std::array<int,2> total{},blocked{},detour{};
        for(const auto& a:tiers){
            if(a.tier==UnitAbstractionTier::routine || !a.can_move)continue;
            ClusterContext ctx{};
            if(!build_cluster_context(b,d,seat,bounds,nullptr,vis,scan,tiers,a.tile,false,{},ctx))continue;
            ++anchors;
            const auto& st=ctx.initial_state;
            for(int i=0;i<st.friendly_count;++i){
                const int source=ctx.friendly_world_tiles[i];
                const auto collect=[&](int follow,int endpoint,int via){
                    if(endpoint<0 || st.tiles[endpoint].occupant_side!=2)return;
                    const int target=st.tiles[endpoint].world_tile;
                    if(!offered.emplace(source,target,follow).second)return;
                    ++total[follow];
                    const MovementOccupancy cleared{target,std::nullopt};
                    const auto real=query_movement(b,d,source,{seat,true,-1,vis,
                        MovementVisibilityMode::restrict_to_visible,{&cleared,1}});
                    const bool possible=std::ranges::find(real.destinations,target)!=real.destinations.end();
                    if((via<0)!=possible)++other;
                    if(!possible)++blocked[follow];
                    const auto relaxed=query_movement(b,d,source,{seat,false,-1,vis}).path_to(target);
                    bool obstacle=false;
                    for(std::size_t j=1;j+1<relaxed.size();++j){
                        const int mid=ctx.tile_map.find(relaxed[j]);
                        if(mid>=0 && st.tiles[mid].occupant_side==2)obstacle=true;
                    }
                    if(obstacle && possible)++detour[follow];
                    if(!possible || obstacle)
                        std::cerr<<key<<'\t'<<source<<'\t'<<target<<'\t'<<follow<<'\t'<<possible<<'\t'<<via<<'\n';
                };
                for(int k=1;k<ctx.action_counts[i];++k){
                    const auto& p=ctx.actions[i][k];
                    if(p.kind==OepActionKind::move_only || p.kind==OepActionKind::move_attack)
                        collect(0,p.landing_idx,p.via_tile_idx);
                }
                for(int k=1;k<ctx.blitz_counts[i];++k){
                    const auto& p=ctx.blitz_options[i][k];
                    if(p.kind==OepActionKind::move_only)collect(1,p.dest_idx,p.via_tile_idx);
                }
            }
        }
        std::cout<<key<<'\t'<<hash<<'\t'<<seat<<'\t'<<anchors;
        for(const auto& group:{total,blocked,detour})for(int n:group)std::cout<<'\t'<<n;
        std::cout<<'\t'<<other<<'\n';
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 2;
}
