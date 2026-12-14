// Link against the current rules and the previous theater_belief.cpp with its
// build_theater_belief_state entry renamed to prior_fit. Use the same resources
// as transfer75.cpp. Requested bytes are measured on this single-threaded probe.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include <bit>

using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;



namespace ew4::rules { extern decltype(build_theater_belief_state) prior_fit; }
static std::size_t all_bytes=0, allocations=0;
void* operator new(std::size_t n){
    all_bytes+=n;
    ++allocations;
    if(auto* p=std::malloc(n?n:1))return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p, std::size_t) noexcept {std::free(p);}
auto fields(const TheaterBeliefState& b){
    return std::tie(b.country,b.round,b.info_set_hash,b.enemy_sample_seed,b.hostile_strategies,
        b.vanished_contacts,b.tile_beliefs,b.sector_beliefs,b.hot_recon_blocks,b.recon_blocks_w,
        b.recon_blocks_h,b.recon_block_potential,b.updated_contacts,b.updated_sector_posture_priors);
}
int main(int argc,char**argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tseat\towners\thypotheses\tsectors\tcount\tbytes\n";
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
        CandidateDecision active(seat,true);
        const auto v=compute_theater_visibility(g.position,d,seat);
        allocations=all_bytes=0;
        const auto cold=prior_fit(g.position,d,g.battle,seat,v);
        auto nc=allocations,bc=all_bytes;
        allocations=all_bytes=0;
        const auto before=prior_fit(g.position,d,g.battle,seat,v);
        auto ca=allocations,ba=all_bytes;
        allocations=all_bytes=0;
        const auto after=build_theater_belief_state(g.position,d,g.battle,seat,v);
        auto cb=allocations,bb=all_bytes;
        if(ca!=cb||ba!=bb)throw std::logic_error("warm allocation drift "+key);
        if(nc!=ca||bc!=ba)std::cerr<<"cold difference "<<key<<" "<<nc<<" "<<ca<<" "<<bc<<" "<<ba<<"\n";
        if(fields(cold)!=fields(after))throw std::logic_error("warmup drift");
        if(fields(before)!=fields(after))throw std::logic_error("belief drift "+key);
        size_t count=0, assigned=0;
        const auto bits=[](double x){return std::bit_cast<std::uint64_t>(x);};
        for(auto& [owner,n]:after.hostile_strategies){
            const auto& m=before.hostile_strategies.at(owner);
            for(size_t i=0;i<n.hypotheses.size();++i){
                if(bits(m.hypotheses[i].probability)!=bits(n.hypotheses[i].probability))
                    throw std::logic_error("posterior "+key);
                ++count;
            }
            for(auto& [sec,x]:n.fronts){
                const auto& y=m.fronts.at(sec);
                if(bits(x.marginal_allocation)!=bits(y.marginal_allocation))throw std::logic_error("marginal");
                for(int i=0;i<6;++i)
                    if(bits(x.allocation[i])!=bits(y.allocation[i])||
                       bits(x.hidden_strength[i])!=bits(y.hidden_strength[i]))throw std::logic_error("exposure");
                ++assigned;
            }
        }
        std::cout<<key<<'\t'<<seat<<'\t'<<after.hostile_strategies.size()<<'\t'<<count<<'\t'
                 <<assigned<<'\t'<<ca<<'\t'<<ba<<'\n';
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
