#include "rules/theater_reachability.hpp"
#include "rules/theater_joint_tree.hpp"
// One diagnostic path per line, from the authorized pre-decision view.
#include "rules/ai_allegiance.hpp"
#include "rules/ai_execution.hpp"
#include "rules/battle_turn.hpp"
#include "rules/ai_candidate.hpp"
#include "runtime/battle_messages.hpp"
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace ew4;
std::string read_data(const fs::path& path) {
    const auto data=tools::read_file(path);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("assets");
    const fs::path assets(argv[1]);
    const auto content_id=read_data(assets/"content-id.txt");
    std::istringstream catalog(read_data(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    std::string tag,file;
    int tile,decision;
    while(std::cin>>tag>>tile>>decision && std::getline(std::cin>>std::ws,file)) {
        const auto original=tools::read_file(file);
        const auto state=persistence::decode_game_save(original,content_id,defs);
        using namespace ew4::rules;
        const auto& g=state.state;
        const auto& b=g.position;
        const int actor=g.turn.current_country;
        const auto seen=compute_theater_visibility(b,defs,actor);
        theater_search::ReachabilityCache cache(b,defs,seen,JointSearchConfig{}.reserve_reach_turns);
        const auto& rx=cache.route(decision,tile);
        std::cout<<tag<<' '<<g.battle.round<<' '<<actor<<' '<<decision<<' '<<tile<<' '
                 <<b.tiles.at(decision).unit.value().identity<<' '<<b.grid.distance(decision,tile)<<' '
                 <<rx.turns<<' '<<rx.tiles.size()<<'\n';
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
