// MSVC x64. Time a single official 1805 decision on each named private checkpoint.
// Clock excludes loading, copying, serialization and hashing. From the input folder,
// read "r<round>-<tick>.ew4save". Feed round/tick pairs on standard input.
#define NOMINMAX
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "runtime/battle_messages.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>
#include <chrono>
#include <array>
#include <filesystem>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "psapi.lib")
namespace fs=std::filesystem;
using namespace ew4;
using namespace ew4::rules;
using Clock=std::chrono::steady_clock;
static std::string read_file_text(const fs::path& p) {
    const auto v=tools::read_file(p);
    return {reinterpret_cast<const char*>(v.data()),v.size()};
}
static std::string sha(std::vector<std::byte> raw) {
    BCRYPT_ALG_HANDLE algo=nullptr;
    if(BCryptOpenAlgorithmProvider(&algo,BCRYPT_SHA256_ALGORITHM,nullptr,0))throw std::runtime_error("hash provider");
    std::array<BYTE,32> hash{};
    const auto result=BCryptHash(algo,nullptr,0,reinterpret_cast<PUCHAR>(raw.data()),static_cast<ULONG>(raw.size()),
                                 hash.data(),static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algo,0);
    if(result)throw std::runtime_error("hash");
    std::ostringstream out;out<<std::hex<<std::setfill('0');
    for (auto x:hash)out<<std::setw(2)<<int(x);
    return out.str();
}
int main(int argc,char**argv)try {
    if(argc!=3 || !SetThreadAffinityMask(GetCurrentThread(),1)) return 2;
    const fs::path assets=argv[1],folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    int round,tick;
    std::cout<<"round\ttick\tenabled\tmode\tsource\tfirst\tsecond\tcard\tkind\tbattle\tstrategy\tstate_sha256\tns\n";
    while(std::cin>>round>>tick){
        const auto key="r"+std::to_string(round)+"-"+std::to_string(tick)+".ew4save";
        const auto orig=persistence::decode_game_save(tools::read_file(folder/key),cid,d);
        if(orig.state.battle.round!=round||orig.state.ai.submitted||orig.state.battle.player_won)return 3;
        auto g=orig.state;
        const auto start=Clock::now();
        const auto cmd=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
        const auto stop=Clock::now();
        const auto plan=cmd.plan.value_or(AiPlan{});
        const auto state=sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport));
        std::cout<<round<<'\t'<<tick<<'\t'<<CandidateDecision::built<<'\t'<<int(cmd.status)<<'\t'<<plan.source
                 <<'\t'<<plan.intermediate<<'\t'<<plan.destination<<'\t'<<plan.card<<'\t'<<int(plan.kind)
                 <<'\t'<<g.battle_random.state()<<'\t'<<g.strategy_random.state()<<'\t'<<state<<'\t'
                 <<std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count()<<'\n';
    }
    PROCESS_MEMORY_COUNTERS m{};
    if(!GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof(m)))return 4;
    std::cerr<<m.PeakWorkingSetSize<<'\n';
    return 0;
} catch (const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
