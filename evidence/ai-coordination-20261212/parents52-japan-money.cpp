// Read the exact Japan turn checkpoints. Card control on an independent copy.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/city_simulation.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/ai_allegiance.hpp"
#include "runtime/battle_messages.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace ew4;
using namespace ew4::rules;
using Path=std::filesystem::path;
static std::string get(const Path& p){
 const auto v=tools::read_file(p);
 return {reinterpret_cast<const char*>(v.data()),v.size()};
}
extern int seen53,cap53,slack53,offer53,can53,pass53,guard53;
int main(int argc,char**argv)try{
 if(argc!=3)return 2;
 const Path catalog=argv[1],dir=argv[2];
 std::istringstream c(get(catalog/"combat-catalog.txt"));
 const auto defs=content::read_combat_catalog(c).definitions;
 const auto cid=get(catalog/"content-id.txt");
 std::cout<<"tick\tsite\tupkeep\tincome\tfood\tmorale\tmoney0\tindustry0\tpurchased\tprice\tmoney1\tindustry1\tupkeep1\tincome1\tfront_calls\tcap\tslack\tlocal\teligible\tfed\tcrowded\tcommand\ttarget\tcard\tstatus\n";
 for(int i:{1096,1115,1117,1172}){
  const auto data=tools::read_file(dir/("japan-"+std::to_string(i)+".ew4save"));
  const auto original=persistence::decode_game_save(data,cid,defs);
  auto g=original.state;
  const auto& b=original.state.position;
  const int n=20,t=i==1096?14029:14456;
  const auto& nation=b.countries.at(n);
  const int sec=site_sector(b,t);
  if(g.turn.current_country!=n || g.ai.submitted || g.ai.followup)throw std::logic_error("wrong decision");
  const auto wallet=sector_funds(b,n,sec);
  auto other=b;
  CardPurchaseResult r{};
  if(can_play_card(other,defs,n,0,t)){
    r=execute_card_purchase(other,defs,n,0,t);
    if(!r.purchased || !r.recruited || !other.tiles[t].unit)throw std::logic_error("control failed");
  }
  const auto remainder=sector_funds(other,n,sec);
  seen53=cap53=slack53=offer53=can53=pass53=guard53=0;
  const auto step=runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
  const auto sub=g.ai.submitted;
  std::cout<<i<<'\t'<<t<<'\t'<<country_food_consumption(b,defs,n)<<'\t'<<country_income(b,defs,n).food
           <<'\t'<<nation.resources.food<<'\t'<<nation.morale_pressure<<'\t'<<wallet.money<<'\t'<<wallet.industry
           <<'\t'<<r.purchased<<'\t'<<r.cost.money<<'\t'<<remainder.money<<'\t'<<remainder.industry
           <<'\t'<<country_food_consumption(other,defs,n)<<'\t'<<country_income(other,defs,n).food
           <<'\t'<<seen53<<'\t'<<cap53<<'\t'<<slack53<<'\t'<<offer53<<'\t'<<can53<<'\t'<<pass53<<'\t'<<guard53
           <<'\t'<<(sub?int(sub->kind):-1)<<'\t'<<(sub?sub->target:-1)<<'\t'<<(sub?sub->card:-1)<<'\t'<<int(step.status)<<'\n';
  if(data!=persistence::encode_game_save(original.state,original.generation,defs,original.viewport))
    throw std::logic_error("source changed");
 }
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
