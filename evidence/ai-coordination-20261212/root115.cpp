// Compile with the generated scratch observation header first on the include path.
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
static std::size_t all_bytes, allocations, checks, attempts, base_count;
void* operator new(std::size_t n) {
    all_bytes += n;
    ++allocations;
    if (auto* p=std::malloc(n?n:1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p, std::size_t) noexcept {std::free(p);}
#include <observe115.hpp>
int main(int argc, char** argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tinput\tsectors\teligible\tattempts\tchecks\trows\tcanonical\tlegal\tu\twiden\toutput"
               "\tallocations\tbytes\tns\n";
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
        CandidateDecision guard(seat,true);
        PreparedDecision prepared(b,d,g.battle,seat,JointSearchConfig{});
        int eligible=0;
        for(const auto& s:prepared.sector_data)eligible+=!s.summary.player_owned;
        attempts=checks=base_count=all_bytes=allocations=0;
        const auto start=std::chrono::steady_clock::now();
        auto t=prepared.generate();
        const auto end=std::chrono::steady_clock::now();
        const auto count=allocations,bytes_requested=all_bytes;
        if(!t.candidates.empty() && !base_count)throw std::logic_error("unexpected solve");
        Record out;
        int legal=0,wide=0;
        out.part(t.info_set_hash,t.ordinary_shortlist_count,t.surge_considered,
                 t.surge_admitted,t.fell_back_to_local,t.fallback_reason);
        for(const auto& c:t.candidates) {
            legal+=c.feasible;
            wide+=c.from_widening;
            out.part(c.id,c.label,c.feasible,c.infeasibility_reason,c.from_widening);
            for(const auto& x:c.directives) {
                out.part(x.sector,int(x.mission),x.target,x.priority,x.budget_floor.money,
                         x.budget_floor.industry,x.budget_floor.food,x.committed_round,
                         x.reviewed_round,x.lead_commander_id);
                for(auto id:x.assigned_reserves)out.part(id);
                for(auto [id,tile]:x.reserve_departures)out.part(id,tile);
            }
            if(c.surge){
                const auto& u=*c.surge;
                out.part(u.country,u.round,u.sector,u.target,u.approach,u.defender,u.vanguard,u.reserve,u.prep);
            }
        }
        if(g!=ready || rng!=random_state(g))return 3;
        std::cout<<key<<'\t'<<hash<<'\t'<<prepared.sector_data.size()<<'\t'<<eligible<<'\t'
                 <<attempts<<'\t'<<checks<<'\t'<<t.candidates.size()<<'\t'<<base_count<<'\t'<<legal
                 <<'\t'<<t.surge_admitted<<'\t'<<wide<<'\t'<<out.hash()<<'\t'<<count<<'\t'<<bytes_requested<<'\t'
                 <<std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count()<<'\n';
    }
    std::cerr<<"sector_size\t"<<sizeof(SectorData)<<'\n';
    return std::cout?0:1;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
