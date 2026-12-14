// Diagnostics over archived 1805 decision states. No new campaigns.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_execution.hpp"
#include "rules/theater_joint_tree.hpp"
#include <type_traits>
#include "rules/ai_plan.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}
std::string streams(const runtime::GameState& w) {
    std::ostringstream out;
    out<<w.battle_random.state()<<'\t'<<w.strategy_random.state()<<'\t'<<w.platform_random.state().rear;
    for (auto word : w.platform_random.state().words) out<<','<<word;
    return out.str();
}
bool success(const AiCommandResult& result) {
    return std::visit([](const auto& x){
        using T=std::decay_t<decltype(x)>;
        if constexpr(std::is_same_v<T, MovementResult>) return x.status==MovementStatus::applied;
        else if constexpr(std::is_same_v<T, AttackResult>) return x.status==AttackStatus::applied;
        else if constexpr(std::is_same_v<T, SupplyResult>) return x.accepted;
        else return x.purchased;
    },result.action);
}
struct Visit {
    std::optional<AiPlan> before,after;
    bool same_stream;
    bool operator==(const Visit&) const=default;
};
bool run_after=false;
std::vector<Visit> seen;
} // namespace

namespace ew4::rules {
extern decltype(plan_ai_production) choose_prior;
extern decltype(plan_ai_production) choose_next;

// Compare at the actual call, sharing the seat, visibility and pre-draw state.
std::optional<AiPlan> plan_ai_production(const CombatSnapshot& pos,const CombatDefinitions& defs,int seat,
    AiSearchBounds bounds,PlatformRandom& r,std::span<const std::uint8_t> vis) {
    require(CandidateDecision::active(seat),"outside acceptance scope");
    auto old_rng=r,new_rng=r;
    const auto old=choose_prior(pos,defs,seat,bounds,old_rng,vis);
    const auto next=choose_next(pos,defs,seat,bounds,new_rng,vis);
    seen.push_back({old,next,old_rng.state()==new_rng.state()});
    r=run_after?new_rng:old_rng;
    return run_after?next:old;
}
} // namespace ew4::rules

namespace {
using World=runtime::GameState;
struct Step {
    int status, nodes;
    std::optional<AiPlan> plan;
    std::optional<AiCommand> command;
    int applied;
    bool no_draw;
    std::vector<Visit> calls;
};
Step advance(World& w,const CombatDefinitions& d,bool after) {
    JointDecisionTrace trace;
    const auto before=streams(w);
    run_after=after;
    seen.clear();
    const auto tick=advance_ai_tick(w.position,d,w.battle,w.turn,w.headquarters,w.ai,w.bounds,
                                  w.battle_random,w.platform_random,false,AiPolicy::enhanced,&w.strategy_random,&trace);
    require(trace.nodes_evaluated<=96,"national budget exceeded");

    const auto cmd=w.ai.submitted;
    const bool quiet=streams(w)==before;
    int accepted=-1;
    if(cmd)accepted=success(settle_ai_command(w.position,d,w.battle,w.turn,w.headquarters,w.ai,
                                            w.battle_random,w.platform_random,AiPolicy::enhanced));
    return Step{int(tick.status),int(trace.nodes_evaluated),tick.plan,cmd,accepted,quiet,seen};
}
std::string plan(const std::optional<AiPlan>& p) {
    if(!p)return "-";
    return std::to_string(int(p->kind))+","+std::to_string(p->source)+","+std::to_string(p->intermediate)+","+
           std::to_string(p->destination)+","+std::to_string(p->card);
}
void record(std::ostream& out,const std::string& name,int seat,int step,const Step& s,const World& w,
            bool after,const std::string& country){
    const auto& a=s.command;
    const auto& n=w.position.countries.at(seat);
    std::string old_plans,new_plans;
    bool equal_rng=true;
    for (const auto& call:s.calls) {
        if(!old_plans.empty()){old_plans+='|';new_plans+='|';}
        old_plans+=plan(call.before);
        new_plans+=plan(call.after);
        equal_rng=equal_rng&&call.same_stream;
    }
    out<<name<<'\t'<<seat<<'\t'<<country<<'\t'<<step<<'\t'<<after<<'\t'<<s.nodes<<'\t'<<s.status<<'\t'
       <<s.calls.size()<<'\t'<<(s.calls.empty()?"-":old_plans)<<'\t'
       <<(s.calls.empty()?"-":new_plans)<<'\t'<<(s.calls.empty()?-1:int(equal_rng))
       <<'\t'<<plan(s.plan)<<'\t'<<(a?int(a->kind):-1)<<'\t'<<(a?a->source:-1)<<'\t'<<(a?a->target:-1)
       <<'\t'<<(a?a->card:-1)<<'\t'<<s.applied<<'\t'<<s.no_draw<<'\t'<<n.resources.money<<'\t'
       <<n.resources.industry<<'\t'<<n.resources.food<<'\t'<<streams(w)<<'\n';
}
void save_copy(const World& w,const CombatDefinitions& d,const fs::path& f){
    require(!fs::exists(f),"checkpoint exists");
    const auto bytes=persistence::encode_game_save(w,1,d);
    std::ofstream stream(f,std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
    require(bool(stream.flush()),"write failed");
}
void inspect(const World& initial,const CombatDefinitions& d,const std::string& name,std::ostream& out,const fs::path& dir) {
    const int seat=initial.turn.current_country,round=initial.battle.round;
    const auto country=initial.position.countries.at(seat).name;
    require(!initial.battle.player_won&&!initial.ai.submitted&&computer_turn(initial.position,seat),"invalid start");
    auto w=initial;
    for(int i=1;i<=512;++i) {
        const auto prior=w;
        const auto s=advance(w,d,false);
        record(out,name,seat,i,s,w,false,country);
        if(std::any_of(s.calls.begin(),s.calls.end(),[](const Visit& v){
            return v.before!=v.after||!v.same_stream;
        })){
            auto alternate=prior;
            const auto t=advance(alternate,d,true);
            require(!t.calls.empty() && t.calls.front()==s.calls.front() && t.nodes==s.nodes,"different source decision");
            record(out,name,seat,i,t,alternate,true,country);
            if(w!=alternate || t.plan!=s.plan || s.command!=t.command || t.applied!=s.applied || s.status!=t.status){
                save_copy(prior,d,dir/(name+"-"+std::to_string(i)+".ew4save"));
                std::cerr<<name<<"\tchange\t"<<i<<'\n';
                return;
            }
        }
        if(w.turn.current_country!=seat || w.battle.round!=round || w.battle.player_won ||
           w.turn.prompt!=TurnPrompt::none || s.status==int(AiTickStatus::country_advanced)){
            std::cerr<<name<<"\tboundary\t"<<i<<'\n';
            return;
        }
        require(s.status!=int(AiTickStatus::inactive),"inactive");
    }
    throw std::runtime_error("seat bound");
}
} // namespace
int main(int argc,char** argv) try {
    require(argc>=4,"assets new_output archive...");
    const fs::path assets=argv[1],dir=argv[2];
    require(fs::create_directory(dir),"output exists");
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    std::ofstream out(dir/"actions.tsv");
    out<<"sample\tseat\tcountry\tstep\tafter\tnodes\tstatus\tcalls\tprior\tnext\tsame_draw\tplan\tcmd\tsrc\tdst\tcard"
          "\tok\tno_draw\tmoney\tindustry\tfood\tbattle\tstrategy\tplatform\n";
    for(int i=3;i<argc;++i){
        const auto path=fs::path(argv[i]);
        const auto bytes=tools::read_file(path);
        const auto save=persistence::decode_game_save(bytes,id,d);
        require(save.format_version==29,"save type");
        inspect(save.state,d,path.stem().string(),out,dir);
        require(persistence::encode_game_save(save.state,save.generation,d,save.viewport)==bytes,"archive changed");
    }
    require(bool(out.flush()),"table output failed");
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';return 1;
}
