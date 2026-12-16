// Isolated ON observer. stdin has "tag path" lines with simple alphanumeric tags.
// Modes 0/1 keep one version throughout. Mode 2 switches only on the first decision.
// An optional new folder receives copies immediately before conflicting tests.
#include "liability251.hpp"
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
        std::cout << "R " << audit251::tick << ' ' << t.round << ' ' << t.country << ' ' << t.info_set_hash
                  << ' ' << t.nodes_evaluated << ' ' << t.candidates.size() << ' ' << t.chosen_candidate_id << '\n';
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
          const int policy,const bool beyond,const fs::path& folder) {
    using namespace audit251;
    ensure(tag.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")==std::string::npos,"Tag");
    const auto bytes=tools::read_file(file);
    const auto orig=persistence::decode_game_save(bytes,content,defs);
    auto g=orig.state;
    const auto& b=g.position;
    const int actor=g.turn.current_country, round=g.battle.round;
    ensure(!g.ai.submitted && !g.ai.followup && g.turn.prompt==TurnPrompt::none && !g.battle.player_won &&
           candidate_theater_policy(b,g.battle,AiPolicy::enhanced) && computer_turn(b,actor),"Need AI decision");
    ensure(persistence::encode_game_save(g,orig.generation,defs,orig.viewport)==bytes,"State roundtrip");
    std::cout<<"B "<<tag<<' '<<round<<' '<<actor<<' '<<b.delegated_turn<<' '<<rng(g)<<'\n';
    Stats stats;
    decision_observer=&stats;
    calls={};
    for(tick=1;tick<=5000;++tick) {
        const int seat=g.turn.current_country;
        if(g.battle.player_won || g.turn.prompt==TurnPrompt::round_notice ||
           !computer_turn(b,seat) || (!beyond && seat!=actor))break;
        if(g.turn.prompt!=TurnPrompt::none) {
            acknowledge_turn_prompt(g.position,defs,g.battle,g.turn,g.battle_random);
            continue;
        }
        mode=policy==1 || (policy==2 && tick==1);
        flipped=false;
        std::optional<runtime::GameState> previous;
        if(!folder.empty() && !g.ai.submitted && !g.ai.followup)previous=g;
        const auto before=b.countries.at(seat).resources;
        const int turn=g.battle.round;
        const auto result=runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
        if(flipped && !folder.empty()) {
            ensure(bool(previous),"Missing decision");
            const auto cut=persistence::encode_game_save(*previous,orig.generation,defs,orig.viewport);
            ensure(persistence::decode_game_save(cut,content,defs).state==*previous,"Copy drift");
            const auto dest=folder/(tag+"_"+std::to_string(tick)+".ew4save");
            ensure(!fs::exists(dest),"Duplicate");
            std::ofstream out(dest,std::ios::binary);
            out.write(reinterpret_cast<const char*>(cut.data()),std::streamsize(cut.size()));
            out.close();
            ensure(bool(out),"Write");
        }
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
    std::cout<<"E "<<tick-1<<' '<<calls[0]<<' '<<calls[1]<<' '<<calls[2]<<' '<<sum<<' '<<rng(g)<<std::endl;
}
}
int main(int argc,char** argv) try {
    ensure(argc==4 || argc==5,"assets policy beyond [new folder]");
    const fs::path assets=argv[1],folder=argc==5?fs::path(argv[4]):fs::path{};
    if(!folder.empty())ensure(fs::create_directory(folder),"Need a fresh directory");
    std::istringstream catalog(text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto id=text(assets/"content-id.txt");
    const int policy=std::stoi(argv[2]);
    ensure(CandidateDecision::built && policy>=0 && policy<=2,"Candidate only");
    std::string tag,file;
    while(std::cin>>tag && std::getline(std::cin>>std::ws,file))
        play(defs,id,file,tag,policy,std::stoi(argv[3])!=0,folder);
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
