// Conditional reset on a private copy at the round boundary. No intervening
// command by a player or another country is assumed. Never used by a planner.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
std::string read_text(const fs::path& p) {
    const auto buf = tools::read_file(p);
    return {reinterpret_cast<const char*>(buf.data()), buf.size()};
}
void check(bool ok) {
    if (!ok) throw std::logic_error("inapplicable condition");
}
int locate(const CombatSnapshot& b,int side, std::uint64_t uid) {
    int found=-1;
    for (int i=0; i<static_cast<int>(b.tiles.size()); ++i) {
        const auto& t=b.tiles[i];
        if(t.unit && t.force_country()==side && t.unit->identity==uid) {
            check(found<0);
            found=i;
        }
    }
    return found;
}
}

int main(int argc,char**argv) try {
    if (argc!=3) return 2;
    const fs::path assets=argv[1], folder=argv[2];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto cid=read_text(assets/"content-id.txt");
    std::string name, file;
    std::uint64_t actor;
    int side;
    std::cout<<"key\tactor\tside\tstart\tround\tsupply_stage\ttile\thp\tage\tfixed\trestore\tcontinue"
               "\tcost\tage_after\tactual\thp_after\n";
    while (std::cin>>name>>file>>side>>actor) {
        const auto data=persistence::decode_game_save(tools::read_file(folder/file),cid,defs);
        const auto& g=data.state;
        check(data.format_version==29 && !g.battle.player_won && !g.ai.submitted &&
              g.turn.prompt==TurnPrompt::round_notice);
        const auto& b=g.position;
        const bool stage=!b.depots.empty() || !b.consignments.empty();
        check(side>g.turn.current_country && b.countries.at(side).ai_controlled);
        const int src=locate(b,side,actor);
        std::cout<<name<<'\t'<<actor<<'\t'<<side<<'\t'<<g.turn.current_country<<'\t'<<g.battle.round<<'\t'
                 <<stage<<'\t'<<src;
        if(src<0) {
            std::cout<<"\t-\t-\t-\t-\t-\t-\t-\t-\t-\n";
            continue;
        }
        auto u=b.tiles[src].unit.value();
        std::cout<<'\t'<<u.strength<<'\t'<<u.turns_isolated<<'\t'<<refreshed_movement(u,defs);
        const int age=u.turns_isolated;
        for(int t:{0,std::min(4,age+1)}) {
            u.turns_isolated=t;
            std::cout<<'\t'<<refreshed_movement(u,defs);
        }
        auto copy=b;
        begin_country_turn(copy,defs,side,g.battle.round);
        const auto& after=copy.tiles.at(locate(copy,side,actor)).unit.value();
        check(after.movement==refreshed_movement(after,defs));
        std::cout<<'\t'<<after.supply_cost<<'\t'<<after.turns_isolated<<'\t'<<after.movement<<'\t'<<after.strength<<'\n';
    }
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
