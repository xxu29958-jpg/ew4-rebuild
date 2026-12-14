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
    std::cout<<"key\tround\tarm\tns\tcycles\tchecks\trows\n";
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
        PreparedDecision old(b,d,g.battle,seat,JointSearchConfig{});
        PreparedDecision current(b,d,g.battle,seat,JointSearchConfig{});
        const auto ref=old.previous();
        const auto now=current.generate();
        const auto size=ref.candidates.size();
        if(now.candidates.size()!=size)return 4;
        for(std::size_t i=0;i<size;++i)
            if(commitment_signature(ref.candidates[i])!=commitment_signature(now.candidates[i]))return 5;
        auto measure=[&](int block, int arm){
            checks=0;
            ULONGLONG t0=0,t1=0;
            if(!QueryThreadCycleTime(GetCurrentThread(),&t0))throw std::runtime_error("counter");
            auto begin=std::chrono::steady_clock::now();
            const auto t=arm ? current.generate() : old.previous();
            auto end=std::chrono::steady_clock::now();
            if(!QueryThreadCycleTime(GetCurrentThread(),&t1))throw std::runtime_error("counter");
            if(t.candidates.size()!=size)throw std::runtime_error("size");
            std::cout<<key<<'\t'<<block<<'\t'<<arm<<'\t'
                     <<std::chrono::duration_cast<std::chrono::nanoseconds>(end-begin).count()
                     <<'\t'<<(t1-t0)<<'\t'<<checks<<'\t'<<size<<'\n';
        };
        for(int block=0;block<8;++block) {
            measure(block,block%2);
            measure(block,1-block%2);
        }
        if(g!=ready || rng!=random_state(g))return 3;
    }
    return std::cout?0:1;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
