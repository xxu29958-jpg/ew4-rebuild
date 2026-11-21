#include "content/combat_catalog.hpp"
#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>

int main(int argc,char** argv) {
    try {
        if (argc!=3) throw std::runtime_error("Pass the APK assets directory and terminal battle evidence directory");
        const std::filesystem::path assets=argv[1], evidence=argv[2];
        std::ifstream catalog_file(assets/"combat-catalog.txt"), content_file(assets/"content-id.txt");
        const auto catalog=ew4::content::read_combat_catalog(catalog_file);
        const auto& defs=catalog.definitions;
        std::ostringstream content;
        content<<content_file.rdbuf();
        const auto read=[&](const auto& name){return ew4::tools::read_file(assets/name);};
        const auto scenario=ew4::content::world_conquest_file;
        const auto battle=ew4::content::load_scenario_setup(scenario,0,read);
        const auto world=ew4::reference::read_world_map(read(ew4::content::scenario_map_file(scenario,battle.header)));
        auto game=ew4::runtime::new_game(battle,world,catalog,content.str(),2,0,1805,nullptr,ew4::rules::BattleRuleset::steady);
        std::ifstream centers(assets/"global/command-centers.txt");
        std::ostringstream orders;
        orders<<centers.rdbuf();
        ew4::runtime::prepare_world_command(game,orders.str());
        if (game.battle.command_centers.empty() || game.position.countries.at(game.turn.current_country).ai_controlled)
            throw std::runtime_error("Expected a French player turn in the world scenario");
        // Move only the calendar. The device still plays all remaining countries
        // with the candidate's formations, orders, economy and random streams.
        game.battle.round=game.battle.round_limit;
        const auto write=[&](const char* name) {
            const auto bytes=ew4::persistence::encode_game_save(game,1,defs);
            std::ofstream output(evidence/name,std::ios::binary);
            output.exceptions(std::ios::failbit | std::ios::badbit);
            output.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
            output.close();
        };
        write("last-round.ew4save");
        while (game.turn.prompt!=ew4::rules::TurnPrompt::none)
            ew4::rules::acknowledge_turn_prompt(game.position,defs,game.battle,game.turn,game.battle_random);
        ew4::rules::advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
        int steps=0;
        while (!game.battle.player_won) {
            if (++steps>100000 || !game.position.countries.at(game.turn.current_country).ai_controlled)
                throw std::runtime_error("Final round did not reach a result during the enemy turn");
            if (game.turn.prompt!=ew4::rules::TurnPrompt::none)
                ew4::rules::acknowledge_turn_prompt(game.position,defs,game.battle,game.turn,game.battle_random);
            else if (!ew4::runtime::present_country_elimination(game))
                ew4::runtime::advance_computer_play(game,defs,ew4::rules::AiPolicy::enhanced);
        }
        if (*game.battle.player_won || game.battle.round!=game.battle.round_limit+1)
            throw std::runtime_error("Expected the published scenario deadline to end the battle");
        write("expected-result.ew4save");
        std::cout<<"Final round settled after "<<steps<<" headless steps\n";
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
