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
// Independent accounting of the existing AI policy, not used to play a command.
struct Ledger{
    int income,upkeep,cities=0,ports=0;
    int allowance()const{return std::min(160,80*cities+48*ports);}
    int room()const{return income+allowance()-upkeep;}
    Ledger(const CombatSnapshot& b,const CombatDefinitions& d,int seat)
        :income(country_income(b,d,seat).food),upkeep(country_food_consumption(b,d,seat)){
        for(auto id:b.countries.at(seat).territory_order){
            const auto& t=b.tiles.at(id);
            if(t.active&&t.construction&&t.construction->facility==1){
                if(t.construction->type==0)++cities;else ++ports;
            }
        }
    }
};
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
void inspect(const CombatDefinitions& d,const persistence::SavedGame& original,int seat,bool first) {
    auto w=original.state;
    auto& b=w.position;
    const bool terminal=w.battle.player_won.has_value();
    require(candidate_theater_policy(b,w.battle,AiPolicy::enhanced),"candidate reach");
    if (first && terminal) {
        require(w.battle.round==1000&&w.battle.round_limit==999&&!w.ai.submitted&&!w.ai.followup&&!b.delegated_turn,
                "not a limit archive");
        w.battle.round_limit=1000;
        w.battle.player_won.reset();
        w.turn=BattleTurnCursor{seat};
        require(!refresh_battle_result(b,w.battle)&&!b.countries.at(seat).turn_started,"not an opening");
        begin_country_turn(b,d,seat,w.battle.round);
    }
    const auto& c=b.countries.at(seat);
    const Ledger x(b,d,seat);
    std::cout<<w.battle.round<<'\t'<<seat<<'\t'<<c.name<<'\t'<<x.income<<'\t'<<x.upkeep<<'\t'<<x.allowance()
             <<'\t'<<x.room()<<'\t'<<c.resources.food<<'\t'<<c.resources.money<<'\t'<<c.resources.industry;
    const auto pre=streams(w);
    if (!first) {
        // Unmodified, possibly terminal board. Branch diagnostics on copies only.
        const CandidateDecision scope(seat,true);
        const auto available=ai_production_availability(b,d,seat);
        for (const auto category : {AiProductionCategory::land,AiProductionCategory::navy}) {
            auto dice=w.platform_random;
            const auto p=plan_ai_production_category(b,d,seat,w.bounds,available,category,dice);
            const int card=p?p->card:-1;
            const int site=p?p->source:-1;
            int delta=-1,ok=-1,spend=-1,metal=-1;
            if (p && p->kind==AiPlanKind::card) {
                auto copy=b;
                require(d.cards.at(card).kind==CardKind::recruit && p->intermediate==site,"expected a recruit");
                const bool legal=can_play_card(b,d,seat,card,site);
                ok=legal&&execute_card_purchase(copy,d,seat,card,site).purchased;
                if(ok) {
                    delta=country_food_consumption(copy,d,seat)-x.upkeep;
                    spend=c.resources.money-copy.countries.at(seat).resources.money;
                    metal=c.resources.industry-copy.countries.at(seat).resources.industry;
                }
            }
            std::cout<<'\t'<<(p?int(p->kind):-1)<<'\t'<<card<<'\t'<<site<<'\t'<<ok<<'\t'<<delta<<'\t'<<spend<<'\t'<<metal
                     <<'\t'<<dice.state().rear;
            for(auto word:dice.state().words)std::cout<<','<<word;
        }
        require(streams(w)==pre && w==original.state,"diagnostic changed input");
        std::cout<<'\n';
        return;
    }
    require(!w.ai.submitted && computer_turn(b,seat) && w.turn.current_country==seat,"wrong decision");
    JointDecisionTrace trace;
    auto tick=advance_ai_tick(b,d,w.battle,w.turn,w.headquarters,w.ai,w.bounds,w.battle_random,w.platform_random,
                              false,AiPolicy::enhanced,&w.strategy_random,&trace);
    require(trace.nodes_evaluated<=96,"budget exceeded");
    const auto a=w.ai.submitted;
    const bool same=pre==streams(w);
    int ok=-1;
    if(a)ok=success(settle_ai_command(b,d,w.battle,w.turn,w.headquarters,w.ai,w.battle_random,w.platform_random,AiPolicy::enhanced));
    const auto p=tick.plan.value_or(AiPlan{});
    const auto& finish=b.countries.at(seat);
    std::cout<<'\t'<<trace.nodes_evaluated<<'\t'<<int(tick.status)<<'\t'<<(tick.plan?int(p.kind):-1)<<'\t'<<p.source<<'\t'
             <<p.intermediate<<'\t'<<p.destination<<'\t'<<p.card<<'\t'<<(a?int(a->kind):-1)<<'\t'<<(a?a->source:-1)
             <<'\t'<<(a?a->target:-1)<<'\t'<<(a?a->card:-1)<<'\t'<<ok<<'\t'<<same<<'\t'<<finish.resources.money
             <<'\t'<<finish.resources.industry<<'\t'<<finish.resources.food<<'\t'<<country_food_consumption(b,d,seat)
             <<'\t'<<streams(w)<<'\n';
}
}
int main(int argc,char**argv)try{
    require(argc==4,"assets list mode (category/first)");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    std::ifstream files(argv[2]);
    std::string mode=argv[3];
    require(mode=="category"||mode=="first","mode");
    std::cout<<"sample\tround\tseat\tcountry\tincome\tupkeep\timports\troom\tfood\tmoney\tindustry";
    if(mode=="first")std::cout<<"\tnodes\tstatus\tkind\tsource\tmid\tdestination\tcard\tcmd\tfrom\tto\tcommand_card"
                              "\tapplied\tno_draw\tmoney2\tindustry2\tfood2\tupkeep2\tbattle\tstrategy\tplatform\n";
    else std::cout<<"\tland_kind\tland_card\tland_site\tland_ok\tland_extra\tland_cash\tland_steel\tland_draw"
                   "\tnavy_kind\tnavy_card\tnavy_site\tnavy_ok\tnavy_extra\tnavy_cash\tnavy_steel\tnavy_draw\n";
    std::string name,path;
    int seat;
    while(files>>name>>seat){
        require(bool(std::getline(files>>std::ws,path)),"save path");
        std::cerr<<name<<' '<<seat<<'\n';
        const auto bytes=tools::read_file(path);
        const auto save=persistence::decode_game_save(bytes,id,d);
        require(save.format_version==29,"not V29");
        std::cout<<name<<'\t';
        inspect(d,save,seat,mode=="first");
        require(persistence::encode_game_save(save.state,save.generation,d,save.viewport)==bytes,"roundtrip");
    }
    require(files.eof(),"invalid list");
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
