// Each input is one tag and filename. Single tick or pulse intervention.
// 1 uses simultaneous pressure, 2 retains the order, 4 reverses traversal.
#include "echo253.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_commitment.hpp"
#include <stdexcept>
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_execution.hpp"
#include "rules/battle_turn.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_joint_tree.hpp"
#include "runtime/battle_messages.hpp"
#include <fstream>
#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
void ensure(bool ok, const char* why) {
    if(!ok) throw std::runtime_error(why);
}
struct Stats final : DecisionObserver {
    void front_candidate(const CombatSnapshot&,int,const FrontOrder&,const TheaterBeliefState*,
                         std::span<const std::uint8_t>,FrontMission,int,int,int,int,int,bool) override {}
    void national_review(const JointDecisionTrace& t,const CombatSnapshot&) override {
        ensure(t.nodes_evaluated>=0 && t.nodes_evaluated<=96,"Review budget");
        std::cout << "R " << audit253::tick << ' ' << t.round << ' ' << t.country << ' ' << t.info_set_hash
                  << ' ' << t.nodes_evaluated << ' ' << t.candidates.size() << ' ' << t.chosen_candidate_id << '\n';
        for(const auto& c:t.candidates) {
            std::cout<<"A "<<c.id<<' '<<c.feasible<<' '<<c.nodes_evaluated<<' '<<c.root_visits<<' '<<c.search_horizon
                     <<' '<<c.allocator_stage_reached<<' '<<c.base_score<<' '<<c.expected_belief_score
                     <<' '<<c.worst_belief_score<<' '<<c.switch_penalty<<' '<<c.total_score<<' '
                     <<c.binding_determinization<<' '<<c.risk_support<<' '<<c.counteraction_kind<<' '
                     <<c.anticipated_counter.kind<<'\n';
            auto [rows, u, lead] = theater_joint_detail::commitment_signature(c);
            std::cout<<"D "<<c.id<<' '<<lead;
            for(const auto& [s,m,tr,p,a,b,f,cr,rr,l,ids,departures]:rows){
                std::cout<<" | "<<s<<' '<<int(m)<<' '<<tr<<' '<<p<<' '<<a<<' '<<b<<' '<<f<<' '<<cr<<' '<<rr<<' '<<l;
                for(const auto id:ids)std::cout<<' '<<id;
                for(const auto& [id,tile]:departures)std::cout<<" d"<<id<<'@'<<tile;
            }
            if(u){
                std::cout<<" u "<<u->country<<' '<<u->round<<' '<<u->sector<<' '<<u->target<<' '<<u->approach
                         <<' '<<u->defender<<' '<<u->vanguard<<' '<<u->reserve<<' '<<u->prep;
            }
            std::cout<<'\n';
        }
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_candidate(int,int,bool,bool) override {}
    void opportunity(const CombatSnapshot&,const CombatDefinitions&,int,
                     const PlanObservation&,const std::optional<AiPlan>&) override {}
    void before_action(const CombatSnapshot&,int,std::string_view,int,int) override {}
    void after_action(const CombatSnapshot&,bool,const AttackResult*) override {}
};
std::string text(const fs::path& file) {
    const auto bytes=tools::read_file(file);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
std::string rng(const runtime::GameState& g) {
    std::ostringstream s;
    s<<g.battle_random.state()<<' '<<g.strategy_random.state()<<' '<<g.platform_random.state().rear;
    for(const auto word:g.platform_random.state().words)s<<','<<word;
    return s.str();
}
void play(const CombatDefinitions& defs,const std::string& content,const fs::path& file,const std::string& tag,
          const int policy,const bool beyond) {
    using namespace audit253;
    ensure(tag.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")==std::string::npos,"Tag");
    const auto bytes=tools::read_file(file);
    const auto orig=persistence::decode_game_save(bytes,content,defs);
    auto g=orig.state;
    const auto& b=g.position;
    const int actor=g.turn.current_country, round=g.battle.round;
    ensure(!g.ai.submitted && !g.ai.followup && g.turn.prompt==TurnPrompt::none && !g.battle.player_won &&
           candidate_theater_policy(b,g.battle,AiPolicy::enhanced) && computer_turn(b,actor),"Need AI decision");
    const auto checked=persistence::encode_game_save(g,orig.generation,defs,orig.viewport);
    ensure((orig.format_version==29 && checked==bytes) ||
           (orig.format_version==28 && persistence::decode_game_save(checked,content,defs).state==g),"Roundtrip");
    std::cout<<"B "<<tag<<' '<<round<<' '<<actor<<' '<<b.delegated_turn<<' '<<rng(g)<<'\n';
    Stats stats;
    decision_observer=&stats;
    counts={};
    for(tick=1;tick<=5000;++tick) {
        const int seat=g.turn.current_country;
        if((!beyond && tick>1) || g.battle.player_won || g.turn.prompt==TurnPrompt::round_notice ||
           !computer_turn(b,seat) || seat!=actor)break;
        if(g.turn.prompt!=TurnPrompt::none) {
            acknowledge_turn_prompt(g.position,defs,g.battle,g.turn,g.battle_random);
            continue;
        }
        mask=tick==1?policy:0;
        const auto before=b.countries.at(seat).resources;
        const int turn=g.battle.round;
        const auto result=runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
        if(tick==1)emit();
        if(result.action) {
            const auto& c=result.action->command;
            const auto after=b.countries.at(seat).resources;
            const auto* hit=std::get_if<AttackResult>(&result.action->action);
            const auto* purchase=std::get_if<CardPurchaseResult>(&result.action->action);
            std::cout<<"C "<<tick<<' '<<turn<<' '<<seat<<' '<<int(c.kind)<<' '<<c.source<<' '<<c.target<<' '
                     <<c.card<<' '<<before.money<<' '<<before.industry<<' '<<after.money<<' '<<after.industry<<' '
                     <<int(purchase && purchase->purchased)<<' '<<(hit && hit->damage_steps.size()>1 ? hit->damage_steps[0].damage:0)
                     <<' '<<(hit && hit->damage_steps.size()>1 ? hit->damage_steps[1].damage:0)<<'\n';
        }
    }
    decision_observer=nullptr;
    ensure(tick<=5000,"Handover did not finish");
    const auto encoded=persistence::encode_game_save(g,orig.generation,defs,orig.viewport);
    ensure(persistence::decode_game_save(encoded,content,defs).state==g,"End drift");
    std::uint64_t sum=0;
    for(auto v:encoded)sum=sum*UINT64_C(1099511628211)+std::uint64_t(v);
    std::cout<<"E "<<tick-1<<' '<<sum<<' '<<rng(g)<<std::endl;
}
}
int main(int argc,char** argv) try {
    ensure(argc==4,"assets mask pulse");
    const fs::path assets=argv[1];
    std::istringstream catalog(text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto id=text(assets/"content-id.txt");
    const int policy=std::stoi(argv[2]);
    ensure(CandidateDecision::built && policy>=0 && policy<=7,"Candidate only");
    std::string tag,file;
    while(std::cin>>tag && std::getline(std::cin>>std::ws,file))
        play(defs,id,file,tag,policy,std::stoi(argv[3])!=0);
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
