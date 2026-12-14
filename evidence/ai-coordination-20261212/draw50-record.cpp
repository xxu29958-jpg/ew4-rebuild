// One official decision per input. Compile the baseline against c8312c2 with /DSTUDY_PREVIOUS.
#define NOMINMAX
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/theater_belief_internal.hpp"
#include <cstring>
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
std::string random_state(const runtime::GameState& g) {
    std::ostringstream out;
    out << g.battle_random.state() << '\t' << g.strategy_random.state() << '\t'
        << g.platform_random.state().rear;
    for (auto word : g.platform_random.state().words) out << ',' << word;
    return out.str();
}
bool accepted(const AiCommandResult& settled) {
    if (const auto* move=std::get_if<MovementResult>(&settled.action))
        return move->status==MovementStatus::applied;
    if (const auto* hit=std::get_if<AttackResult>(&settled.action))
        return hit->status==AttackStatus::applied;
    if (const auto* card=std::get_if<CardPurchaseResult>(&settled.action))
        return card->purchased;
    if (const auto* commander=std::get_if<CommanderPurchaseResult>(&settled.action))
        return commander->purchased;
    return std::get<SupplyResult>(settled.action).accepted;
}

std::string digest(const std::string& s) {
    std::vector<std::byte> b(s.size());
    std::memcpy(b.data(),s.data(),s.size());
    return sha(std::move(b));
}
std::string order_signature(const JointCandidate& c) {
    std::ostringstream out;
    for (const auto& d:c.directives) {
        out<<'['<<d.sector<<','<<int(d.mission)<<','<<d.target<<','<<d.priority<<','
           <<d.budget_floor.money<<','<<d.budget_floor.industry<<','<<d.budget_floor.food<<','
           <<d.committed_round<<','<<d.reviewed_round<<','<<d.lead_commander_id;
        for (auto id:d.assigned_reserves) out<<'r'<<id;
        for (auto [id,t]:d.reserve_departures) out<<'d'<<id<<'@'<<t;
        out<<']';
    }
    if (c.surge) {
        const auto& u=*c.surge;
        out<<'U'<<u.country<<','<<u.round<<','<<u.sector<<','<<u.target<<','<<u.approach<<','
           <<u.defender<<','<<u.vanguard<<','<<u.reserve<<','<<u.prep;
    }
    return out.str();
}
int main(int argc,char**argv)try {
    if(argc!=3 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1],folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key;
    int seat;
    std::cout<<"key\tround\tseat\tbuilt\tallied\tinfo\tsample\tlegal\tu\tmode\tdraws\tfinalists"
                "\tnodes\tchosen\tscore\tpool\tranking\torders\tcmd\tok\tpre_rng\trng\tsettled_rng\tplan_sha256\tend_sha256\tns\n";
    while(std::cin>>key>>seat) {
        const auto bytes=tools::read_file(folder/(key+".ew4save"));
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        const auto& original=orig.state;
        const auto& board=original.position;
        if(original.turn.current_country!=seat || original.ai.submitted || original.battle.player_won ||
           original.turn.prompt!=TurnPrompt::none || orig.format_version!=29)throw std::runtime_error(key+" invalid input");
        auto g=original;
        JointDecisionTrace trace;
        const auto start=Clock::now();
        (void)runtime::advance_computer_play(g,d,AiPolicy::enhanced,&trace);
        const auto stop=Clock::now();
        if(trace.country!=seat || trace.nodes_evaluated>96 || trace.candidates.empty())
            throw std::runtime_error(key+" invalid review");
        const auto vis=compute_theater_visibility(board,d,seat);
        int allies=0;
        for(int t=0;t<board.grid.tile_count();++t) {
            if(!is_tile_directly_visible(board,vis,t))continue;
            const auto& cell=board.tiles.at(t);
            if(cell.unit && cell.force_country() && *cell.force_country()!=seat &&
               countries_allied(board,seat,*cell.force_country()))++allies;
        }
        std::uint64_t sample=trace.info_set_hash;
#ifndef STUDY_PREVIOUS
        if(CandidateDecision::built) {
            const auto keys=belief_detail::observation_hashes(board,seat,g.battle.round,vis,trace.contacts,true);
            if(keys.info_set!=trace.info_set_hash)throw std::logic_error(key+" stale observation");
            sample=keys.enemy_sample_seed;
        }
#endif
        std::ostringstream pool,ranks,cmd;
        int valid=0;
        for(const auto& c:trace.candidates) {
            valid+=c.feasible;
            pool<<c.id<<'/'<<c.feasible<<'/'<<c.infeasibility_reason<<'/'<<c.from_widening<<'/'<<order_signature(c)<<'|';
            ranks<<c.id<<'/'<<c.allocator_stage_reached<<'/'<<c.root_visits<<'/'<<c.nodes_evaluated<<'/'
                 <<c.effective_visits<<'/'<<c.search_horizon<<'/'<<c.total_score<<'/'<<c.base_score<<'|';
        }
        const auto plan=sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport));
        const auto initial=digest(random_state(original)),rng=digest(random_state(g));
        int ok=-1;
        if(g.ai.submitted) {
            const auto c=*g.ai.submitted;
            const auto settled=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            if(!settled.action || settled.action->command!=c)throw std::logic_error(key+" lost command");
            ok=accepted(*settled.action);
            cmd<<int(c.kind)<<','<<c.country<<','<<c.source<<','<<c.target<<','<<c.card<<','<<c.offer<<','<<c.instant;
        } else cmd<<"-";
        const auto end=sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport));
        if(persistence::encode_game_save(original,orig.generation,d,orig.viewport)!=bytes)throw std::logic_error("input changed");
        const auto* selected=trace.chosen();
        std::cout<<key<<'\t'<<g.battle.round<<'\t'<<seat<<'\t'<<CandidateDecision::built<<'\t'<<allies<<'\t'
                 <<trace.info_set_hash<<'\t'<<sample<<'\t'<<valid<<'\t'<<trace.surge_admitted<<'\t'<<trace.adjudication_mode
                 <<'\t'<<trace.adjudication_panel_draws<<'\t'<<trace.adjudication_finalists<<'\t'<<trace.nodes_evaluated
                 <<'\t'<<trace.chosen_candidate_id<<'\t'<<(selected?selected->total_score:0)<<'\t'<<digest(pool.str())
                 <<'\t'<<digest(ranks.str())<<'\t'<<(selected?digest(order_signature(*selected)):"-")<<'\t'<<cmd.str()
                 <<'\t'<<ok<<'\t'<<initial<<'\t'<<rng<<'\t'<<digest(random_state(g))<<'\t'<<plan<<'\t'<<end
                 <<'\t'<<std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count()<<'\n';
    }
    PROCESS_MEMORY_COUNTERS m{};
    if(!GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof(m)))return 4;
    std::cerr<<m.PeakWorkingSetSize<<'\n';
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
