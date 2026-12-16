#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_front.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_ismcts.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_reachability.hpp"
#include "duel_record.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
using namespace ew4::rules::theater_search;

namespace {

std::string read_text(const fs::path& p) {
    const auto b = tools::read_file(p);
    return std::string(reinterpret_cast<const char*>(b.data()), b.size());
}
}

int main(int argc,char**argv) {
 if(argc<4)return 1;
 const fs::path assets=argv[1];
 std::istringstream c(read_text(assets/"combat-catalog.txt"));
 auto d=content::read_combat_catalog(c).definitions;
 auto decode=[&](const fs::path& p){return persistence::decode_game_save(tools::read_file(p),read_text(assets/"content-id.txt"),d);};
 const auto ref=decode(argv[2]);
 bool fail=false;
 for(int i=3;i<argc;++i){
  auto save=decode(argv[i]);
    auto& x=save.state;
  std::cout<<"gen="<<save.generation<<"\tbefore_match="<<(x==ref.state)<<"\tprompt="<<int(x.turn.prompt)<<"\t";
  if(x.turn.prompt==TurnPrompt::round_notice)
    acknowledge_turn_prompt(x.position,d,x.battle,x.turn,x.battle_random);
  const auto& y=ref.state;
  std::cout<<argv[i]<<"\tv="<<save.format_version<<"\tgen="<<save.generation<<"\tR="<<x.battle.round<<"\tseat="<<x.turn.current_country<<"\tall="<<(x==y)<<"\tpos="<<(x.position==y.position)<<"\tturn="<<(x.turn==y.turn)<<"\tbattle="<<(x.battle_random.state()==y.battle_random.state())<<"\tplatform="<<(x.platform_random.state()==y.platform_random.state())<<"\tstrategy="<<(x.strategy_random.state()==y.strategy_random.state())<<"\n";
  if(x!=y)fail=true;
 }
 return fail?2:0;
}
