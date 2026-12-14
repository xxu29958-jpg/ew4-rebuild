// Feed original, hash-checked V29 saves. Do not run any turn or fit a model.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include <bit>

using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;

struct Record {
    std::ostringstream data;
    template<class... T> void part(const T&... x) { ((data<<x<<','),...); data<<'|'; }
    void real(double x) { part(std::bit_cast<std::uint64_t>(x)); }
    std::string hash() const { return digest(data.str()); }
};

#ifndef HARVEST_OLD
#include "combat_harvest.hpp"
#endif

int main(int argc, char** argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tinput\tsector\tprimary\trequested\tpresent\told\tfixed\tdetail\n";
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
        const auto& b=g.position;
        const auto rng = random_state(g);
        const auto visible=compute_theater_visibility(b,d,seat);
        const auto belief=build_theater_belief_state(b,d,g.battle,seat,visible);
        auto pool=collect_reserve_pool(b,d,seat,visible,b.countries.at(seat).theater_directives);
        ReachabilityCache reach(b,d,visible,2);
        auto topology=theater_connectivity(b);
        auto sectors=build_sector_summaries(b,d,g.battle,seat,pool,visible,belief,reach,*topology);
        for(int m=-1;m<3;++m) {
            const auto override_mission = m < 0 ? std::nullopt : std::optional{static_cast<FrontMission>(m)};
            auto rows=extract_theater_combat_samples(b,d,g.battle,seat,override_mission);
            for(const auto& s:sectors) {
                if(s.summary.player_owned)continue;
                const int k=s.summary.sector;
                const int primary=s.summary.primary_subfront;
                Record record;
                int mask=0, old=-1, fixed=-1;
                for(const auto& r:rows) {
                    if(r.sector!=k)continue;
                    int idx=r.subfront_index;
                    if(idx<0 || idx>=s.summary.subfront_count || (mask&(1<<idx)))return 3;
                    mask|=1<<idx;
                    const auto& fv=r.features.x;
                    if(fv.at(21)!=float(r.mission==FrontMission::advance) ||
                       fv.at(22)!=float(r.mission==FrontMission::defend) ||
                       fv.at(23)!=float(r.mission==FrontMission::regroup || r.mission==FrontMission::restore_supply))
                        throw std::logic_error("bad mission vector");
                    if(idx==0)old=int(r.mission);
                    bool selected=idx==primary;
#ifndef HARVEST_OLD
                    if(r.primary_subfront!=primary)throw std::logic_error("authority");
                    if(override_mission) {
                        auto order=harvest::intervention(r,*override_mission,g.battle.round);
                        if(order.has_value()!=selected)throw std::logic_error("selection");
                        if(order && (order->sector!=k || order->mission!=r.mission ||
                           order->committed_round!=g.battle.round || order->reviewed_round!=g.battle.round))
                            throw std::logic_error("assignment");
                        selected=order.has_value();
                    }
#endif
                    if(selected)fixed=int(r.mission);
                    record.part(idx,int(r.mission),r.own_strength,r.enemy_strength,r.target_tile,r.key_city_tile,
                                r.depth_fallback_tile,r.initial_target_owner,r.target_was_hostile_city);
                    for(auto x:fv)record.real(x);
                    for(auto x:{r.lanch_p_cap,r.lanch_p_hold,r.lanch_own_loss,r.lanch_foe_loss})record.real(x);
                    for(auto [id,hp]:r.own_units)record.part(1,id,hp);
                    for(auto [id,hp]:r.enemy_units)record.part(2,id,hp);
                }
                if(!mask)continue;
                if(m>=0 && fixed>=0 && m!=fixed)throw std::logic_error("wrong primary");
                std::cout<<key<<'\t'<<hash<<'\t'<<k<<'\t'<<primary<<'\t'<<m<<'\t'<<mask
                         <<'\t'<<old<<'\t'<<fixed<<'\t'<<record.hash()<<'\n';
            }
        }
        if(rng!=random_state(g))return 4;
        std::cout<<key<<'\t'<<hash<<"\t-1\t-1\t-1\t0\t-1\t-1\t"<<digest(rng)<<'\n';
    }
    return std::cout ? 0 : 1;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
