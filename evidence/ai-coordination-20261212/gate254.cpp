// Compare the eligibility of historical pre-command cuts in the holdout.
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
    while(std::cin>>tag && std::getline(std::cin>>std::ws,file)) {
        const auto original=tools::read_file(file);
        const auto state=persistence::decode_game_save(original,content_id,defs);
        using namespace ew4::rules;
        const auto& g=state.state;
        const auto& b=g.position;
        const int actor=g.turn.current_country;
        const bool ready=!g.ai.submitted && !g.ai.followup && g.turn.prompt==TurnPrompt::none && !g.battle.player_won &&
            candidate_theater_policy(b,g.battle,AiPolicy::enhanced) && computer_turn(b,actor);
        std::cout<<tag<<' '<<state.format_version<<' '<<g.battle.round<<' '<<actor<<' '<<ready<<' '
                 <<bool(g.ai.submitted)<<' '<<bool(g.ai.followup)<<' '<<int(g.turn.prompt)<<' '
                 <<bool(g.battle.player_won)<<' '<<b.delegated_turn<<'\n';
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
