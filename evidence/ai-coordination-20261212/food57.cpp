// R1000 ledger only. One conditional country opening, no next seat or global tick.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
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
struct Tables {
    std::ofstream supply,sites;
    explicit Tables(const fs::path& folder)
        :supply(folder/"food57-income.tsv"),sites(folder/"food57-sites.tsv"){
        supply<<"game\tseat\tbefore\tincome\tupkeep\tpaid\tfood\tpressure\tunits\tpanic\tmoney\tindustry"
                "\tfree_money\tfree_industry\tadmin\tmarkets\taffordable\tcities\tdevelop\tfarms\timprove"
                "\trepair_gain\ttile_food\ttech\tkind\tsource\tcard\tspent\tstock_change\tincome_change\n";
        sites<<"game\tseat\ttile\tsector\tcash\tindustry\ttype\tlevel\tfacility\tdurability\tfire\tdisrupted"
               "\tguest\tfood\tmarket\tprice50\tprice250\ttrade50\ttrade250\tcan_develop\tcan_place"
               "\tcan_upgrade\tgain\tcan_repair\trepair_gain\n";
    }
};
void analyze(Tables& out,const CombatDefinitions& defs,const persistence::SavedGame& save,
             const std::string& game,int seat) {
    auto w=save.state;
    auto& b=w.position;
    const auto& initial=save.state.position.countries.at(seat);
    require(!w.ai.submitted && !w.ai.followup && initial.ai_controlled && !b.delegated_turn &&
            !initial.turn_started && b.city_industry, "context mismatch");
    w.battle.round_limit=1000;
    w.battle.player_won.reset();
    w.turn=BattleTurnCursor{seat};
    const auto start=begin_country_turn(b,defs,seat,w.battle.round);
    const auto& n=b.countries.at(seat);
    const auto cash=n.resources;
    auto free=cash;
    for (const auto& local:n.sector_budgets) {
        free.money-=local.second.money;
        free.industry-=local.second.industry;
    }
    require(free.money>=0 && free.industry>=0,"overcommitted");
    const auto troops=formation_tiles(b,seat);
    const int panic=int(std::count_if(troops.begin(),troops.end(),[&](int t){return b.tiles.at(t).unit->morale==-3;}));
    int markets=0,liquid=0,cities=0,develop=0,farms=0,improve=0,repair_gain=0,food=0;
    const int income=country_income(b,defs,seat).food;
    for(int t:n.territory_order) {
        const auto& cell=b.tiles.at(t);
        if(!cell.construction)continue;
        const auto& c=*cell.construction;
        const auto funds=sector_funds(b,seat,site_sector(b,t));
        const int produced=tile_income(cell,defs,b.dynamic_battlefield).food;
        food+=produced;
        const bool market=market_available(b,seat,t,w.battle.game_mode);
        const auto small=market?quote_trade(b,seat,t,2):TradeQuote{};
        const auto large=market?quote_trade(b,seat,t,3):TradeQuote{};
        const bool city=c.type==0, farm=c.type==4;
        const bool admin=city && can_develop(b,seat,t,ReformTrack::admin_mob);
        const bool place=farm && can_place_card(b,defs,seat,44,t);
        const bool upgrade=place && can_play_card(b,defs,seat,44,t);
        const bool repair=can_repair_construction(b,seat,t);
        int gain=0,restored=0;
        if (place) {
            auto step=cell;
            step.construction=upgraded_construction(c,b.dynamic_battlefield);
            gain=tile_income(step,defs,b.dynamic_battlefield).food-produced;
        }
        if (repair && farm) {
            auto fixed=b;
            require(execute_repair_construction(fixed,seat,t),"repair rejected");
            restored=country_income(fixed,defs,seat).food-income;
        }
        markets+=market;liquid+=market && (small.affordable || large.affordable);cities+=city;
        develop+=admin;farms+=farm;improve+=upgrade && gain>0;repair_gain+=restored;
        if (!city && !market && !farm && !produced) continue;
        out.sites<<game<<'\t'<<seat<<'\t'<<t<<'\t'<<site_sector(b,t)<<'\t'<<funds.money<<'\t'<<funds.industry
                 <<'\t'<<c.type<<'\t'<<c.level<<'\t'<<c.facility<<'\t'<<c.durability<<'\t'<<cell.fire
                 <<'\t'<<cell.industry_disrupted<<'\t'<<cell.guest_country.value_or(-1)<<'\t'<<produced<<'\t'<<market
                 <<'\t'<<(market?small.cost.money:-1)<<'\t'<<(market?large.cost.money:-1)
                 <<'\t'<<(market && small.affordable)<<'\t'<<(market && large.affordable)<<'\t'<<admin
                 <<'\t'<<place<<'\t'<<upgrade<<'\t'<<gain<<'\t'<<repair<<'\t'<<restored<<'\n';
    }
    const CandidateDecision scope(seat,candidate_theater_policy(b,w.battle,AiPolicy::enhanced));
    require(CandidateDecision::active(seat),"candidate build required");
    const auto plan=front_provisions(b,defs,seat);
    auto trial=b;
    if (plan) {
        const int t=plan->source;
        if (plan->kind==AiPlanKind::trade)
            require(execute_trade(trial,seat,t,w.battle.game_mode,plan->card),"trade rejected");
        else if (plan->kind==AiPlanKind::reform)
            require(develop_country(trial,seat,t,static_cast<ReformTrack>(plan->card)),"reform rejected");
        else if (plan->kind==AiPlanKind::card)
            require(execute_card_purchase(trial,defs,seat,plan->card,t).purchased,"card rejected");
        else throw std::runtime_error("unknown provision");
    }
    const auto& updated=trial.countries.at(seat);
    out.supply<<game<<'\t'<<seat<<'\t'<<initial.resources.food<<'\t'<<start.income.food<<'\t'<<start.food_consumed
              <<'\t'<<n.last_food_paid.value_or(-1)<<'\t'<<cash.food<<'\t'<<n.morale_pressure<<'\t'<<troops.size()<<'\t'<<panic
              <<'\t'<<cash.money<<'\t'<<cash.industry<<'\t'<<free.money<<'\t'<<free.industry
              <<'\t'<<n.reform_level(ReformTrack::admin_mob)<<'\t'<<markets<<'\t'<<liquid<<'\t'<<cities<<'\t'<<develop
              <<'\t'<<farms<<'\t'<<improve<<'\t'<<repair_gain<<'\t'<<food<<'\t'<<n.income_technology.food
              <<'\t'<<(plan?int(plan->kind):-1)<<'\t'<<(plan?plan->source:-1)<<'\t'<<(plan?plan->card:-1)
              <<'\t'<<cash.money-updated.resources.money<<'\t'<<updated.resources.food-cash.food
              <<'\t'<<country_income(trial,defs,seat).food-income<<'\n';
}
} // namespace
int main(int argc,char** argv) try {
    require(argc>=5,"assets new_directory save seat-list [save seat-list...]");
    require(argc%2==1,"argument count");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto content=read_text(assets/"content-id.txt");
    require(fs::create_directory(argv[2]),"use a fresh destination");
    Tables out(argv[2]);
    for (int i=3;i<argc;i+=2) {
        const fs::path file=argv[i];
        const auto game=file.parent_path().filename().string();
        std::string spec=argv[i+1];
        std::replace(spec.begin(),spec.end(),',',' ');
        std::istringstream seats(spec);
        const auto bytes=tools::read_file(file);
        const auto original=persistence::decode_game_save(bytes,content,defs);
        const auto& b=original.state.battle;
        require(original.format_version==29 && b.round==1000 && b.round_limit==999 && b.player_won==false,"archive type");
        int seat;
        while (seats>>seat) {
            std::cerr<<game<<' '<<seat<<'\n';
            analyze(out,defs,original,game,seat);
        }
        require(seats.eof() && persistence::encode_game_save(original.state,original.generation,defs,original.viewport)==bytes,
                "archive drift or malformed seat list");
    }
    require(out.supply.flush() && out.sites.flush(),"write failure");
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
