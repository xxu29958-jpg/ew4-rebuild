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
struct Actor {
    std::uint64_t id=0;
    int owner=-1, host=-1, hp=0, category=-1, building=-1, sea=-1, transported=-1;
};
Actor at(const CombatSnapshot& b, const CombatDefinitions& d, int tile) {
    Actor x;
    if (tile<0 || tile>=int(b.tiles.size())) return x;
    const auto& cell=b.tiles.at(tile);
    x.host=cell.country.value_or(-1);
    x.building=cell.construction ? cell.construction->type : -1;
    x.sea=cell.terrain_id==1;
    if (cell.unit) {
        x.id=cell.unit->identity;
        x.hp=cell.unit->strength;
        x.owner=cell.force_country().value_or(-1);
        x.category=int(d.armies.at(cell.unit->definition_index).category);
        x.transported=cell.unit->transported;
    }
    return x;
}
#include "rules/country_turn.hpp"
// Advance independent V29 checkpoints by exactly one decision and its submitted command.
// Input lines: label relative_path sha256 1. No manual moves or alteration of active seats.
#include "rules/decision_observer.hpp"
#ifdef OBSERVE_PARENTS
extern int mode52,calls52;
extern std::string case52;
#endif
struct Record52 final : DecisionObserver {
    int count=0,target=-1,section=-1,task=-1,anchor=-1,review=0,nodes=0;
    std::string via="-",planner="-",portfolio;
    OepDecisionTelemetry t;
    void front_candidate(const CombatSnapshot&,int,const FrontOrder&,const TheaterBeliefState*,
                         std::span<const std::uint8_t>, FrontMission,int,int,int,int,int,bool) override {}
    void national_review(const JointDecisionTrace& trace,const CombatSnapshot&) override {
        ++review;
        nodes=trace.nodes_evaluated;
        if(nodes>96)throw std::logic_error("budget");
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_decision(const OepDecisionTelemetry& x)override{++count;t=x;}
    void oep_candidate(int to,int dst,bool wait,bool conditional)override{
        if(!portfolio.empty())portfolio+='|';
        portfolio+=std::to_string(to)+","+std::to_string(dst)+","+std::to_string(wait)+","+std::to_string(conditional);
    }
    void opportunity(const CombatSnapshot&,const CombatDefinitions&,int,const PlanObservation& w,
                     const std::optional<AiPlan>&)override{
        via=w.source;planner=w.planner_owner;anchor=w.anchor;
        if(w.order){
            target=w.order->target;section=w.order->sector;task=int(w.order->mission);
        }
    }
    void before_action(const CombatSnapshot&,int,std::string_view,int,int) override {}
    void after_action(const CombatSnapshot&,bool,const AttackResult*) override {}
};
int main(int argc,char**argv)try{
    if(argc!=3 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1],folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key,path,hash;
    int enabled;
    std::cout<<"key\tbuilt\tround\tseat\twas_follow\toutcome\tcount\ttarget\tsector\tmission\tvia\tplanner\tanchor"
               "\treviews\tnodes\tplan_kind\tunit\tsrc\tstop\tdst\tcommand\tok\tself\tother\tsplash\tclaimed\tcities"
               "\topp\topp_owner\thp\topp_hp\ts1\ts2\ttotal\tactive\tportfolio\tpre_rng\trng\tend_rng\tplan_sha\tend_sha\tns\n";
    while(std::cin>>key>>path>>hash>>enabled){
        if(!enabled)continue;
        const auto bytes=tools::read_file(folder/path);
        if(sha(bytes)!=hash)throw std::logic_error("input changed "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        const auto& initial=orig.state;
        auto g=initial;
        const auto seat=g.turn.current_country;
        if(g.ai.submitted || g.battle.player_won || g.turn.prompt!=TurnPrompt::none ||
            orig.format_version!=29 || !computer_turn(g.position,seat)){
            std::cerr<<"skip\t"<<key<<'\t'<<bool(g.ai.submitted)<<'\t'<<bool(g.battle.player_won)
                     <<'\t'<<int(g.turn.prompt)<<'\t'<<orig.format_version<<'\t'<<seat<<'\n';
            continue;
        }
#ifdef OBSERVE_PARENTS
        case52=key;calls52=0;mode52=0;
#endif
        Record52 record;
        decision_observer=&record;
        const auto start=Clock::now();
        auto res=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
        const auto stop=Clock::now();
        decision_observer=nullptr;
        const auto& t=record.t;
        const auto submitted=g.ai.submitted;
        const auto plan=res.plan.value_or(AiPlan{});
        const auto a=at(initial.position,d,submitted?submitted->source:plan.source);
        const auto z=at(initial.position,d,submitted?submitted->target:plan.intermediate);
        const auto h=[&](const runtime::GameState& b){return sha(persistence::encode_game_save(b,orig.generation,d,orig.viewport));};
        const auto ph=h(g),pr=digest(random_state(initial)),cr=digest(random_state(g));
        std::ostringstream cmd;
        int ok=-1,own=0,enemy=0,splash=0,claims=0,cities=0;
        if(submitted){
            const auto c=*submitted;
            if(c.country!=seat)throw std::logic_error("wrong controller");
            const auto settled=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            if(!settled.action || settled.action->command!=c)throw std::logic_error("lost "+key);
            ok=accepted(*settled.action);
            cmd<<int(c.kind)<<','<<c.country<<','<<c.source<<','<<c.target<<','<<c.card<<','<<c.offer<<','<<c.instant;
            if(const auto* m=std::get_if<MovementResult>(&settled.action->action);ok && m){
                if(!a.id || a.id!=at(g.position,d,c.target).id || a.owner!=seat)throw std::logic_error("arrival "+key);
                for(const auto& ch:m->territory_changes){
                    const auto& tile=g.position.tiles.at(ch.tile);
                    if((tile.terrain_id==1 && !tile.construction) || ch.before==seat || ch.after!=seat)continue;
                    ++claims;
                    if(tile.construction && tile.construction->type==0)++cities;
                }
            }
            if(const auto* hit=std::get_if<AttackResult>(&settled.action->action);ok && hit){
                if(!a.id || !z.id || a.owner!=seat || hit->damage_steps.size()<2)throw std::logic_error("fight "+key);
                own=std::min(a.hp,hit->damage_steps[0].damage);
                enemy=std::min(z.hp,hit->damage_steps[1].damage);
                splash=hit->side_damage;
            }
        }else cmd<<"-";
        if(h(initial)!=hash)throw std::logic_error("source "+key);
        std::cout<<key<<'\t'<<CandidateDecision::built<<'\t'<<initial.battle.round<<'\t'<<seat<<'\t'
                 <<bool(initial.ai.followup)<<'\t'<<t.outcome<<'\t'<<record.count<<'\t'<<record.target<<'\t'
                 <<record.section<<'\t'<<record.task<<'\t'<<record.via<<'\t'<<record.planner<<'\t'<<record.anchor<<'\t'
                 <<record.review<<'\t'<<record.nodes<<'\t'<<(res.plan?int(plan.kind):-1)<<'\t'<<a.id<<'\t'
                 <<plan.source<<'\t'<<plan.intermediate<<'\t'<<plan.destination<<'\t'<<cmd.str()<<'\t'
                 <<ok<<'\t'<<own<<'\t'<<enemy<<'\t'<<splash<<'\t'<<claims<<'\t'<<cities<<'\t'<<z.id<<'\t'
                 <<z.owner<<'\t'<<a.hp<<'\t'<<z.hp<<'\t'<<t.best_ply1_score<<'\t'<<t.best_ply2_delta<<'\t'
                 <<t.best_total_score<<'\t'<<t.non_wait_actions<<'\t'<<(record.portfolio.empty()?"-":record.portfolio)
                 <<'\t'<<pr<<'\t'<<cr<<'\t'<<digest(random_state(g))<<'\t'<<ph<<'\t'<<h(g)<<'\t'
                 <<std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count()<<'\n';
    }
    PROCESS_MEMORY_COUNTERS m{};
    if(!GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof(m)))return 4;
    std::cerr<<"peak\t"<<m.PeakWorkingSetSize<<'\n';
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
