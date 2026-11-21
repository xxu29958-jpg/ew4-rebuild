#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/trade.hpp"
#include "runtime/new_game.hpp"
#include <iostream>

namespace {
using namespace ew4;
namespace fs = std::filesystem;
constexpr char pack[] = "two-town-conquest";

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void play(const std::string& phase, const fs::path& assets, const fs::path& slot, int seat) {
    content::CombatCatalog catalog;
    auto& defs = catalog.definitions;
    defs.terrain_type_by_id[0] = 0;
    defs.terrain_movement[0] = 1;
    defs.construction_avoid[0] = {0};
    defs.construction_supply[0] = {0};
    defs.construction_income[0] = {{7, 2, 3}};
    const int treasury = seat == 0 ? 40 : 73;
    if (phase == "open") {
        auto scenario = content::load_scenario_setup(content::world_conquest_file, seat,
            [&](const auto& name) { return tools::read_file(assets / name); });
        reference::WorldMap world{2, 1, std::vector<std::array<std::byte, 12>>(2)};
        for (auto& tile : world.cells) tile[4] = std::byte{11};
        auto game = runtime::new_game(scenario, world, catalog, pack, 2, seat, 1805);
        const auto& country = game.position.countries.at(seat);
        expect(game.turn.current_country == seat && !country.ai_controlled &&
               game.position.countries.at(1 - seat).ai_controlled, "Wrong player at start");
        expect(country.resources == rules::ResourceAmounts{treasury, 10, 20},
               "Selected opening supplied the wrong treasury or charged turn one");
        rules::acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
        expect(!rules::execute_trade(game.position, seat, 1 - seat, game.battle.game_mode, 0),
               "An enemy market accepted the player's order");
        expect(!rules::execute_trade(game.position, seat, seat, game.battle.game_mode, 3),
               "An unaffordable food order was accepted");
        expect(rules::execute_trade(game.position, seat, seat, game.battle.game_mode, 0),
               "Could not buy two industry for 30 gold at the home market");
        expect(persistence::save_game(slot, game, defs, 0) == 1, "Opening did not reach disk");
        return;
    }
    expect(phase == "resume", "Unknown player session");
    auto loaded = persistence::load_game(slot, pack, defs);
    expect(loaded.saved && loaded.saved->generation == 1, "Missing opening save");
    auto& game = loaded.saved->state;
    expect(game.turn.current_country == seat && game.battle.round == 1 &&
           game.turn.prompt == rules::TurnPrompt::none, "Resume replayed the turn notice or switched players");
    expect(game.position.countries.at(seat).resources == rules::ResourceAmounts{treasury - 30, 12, 20},
           "Accepted trade was lost, duplicated, or a rejected trade charged the player");
    for (int i = 0; i < 2; ++i) {
        rules::advance_battle_turn(game.position, defs, game.battle, game.turn, game.battle_random);
    }
    expect(game.turn.current_country == seat && game.battle.round == 2 && !game.battle.player_won.has_value(),
           "Expected the second player turn in an ongoing conquest");
    expect(game.position.countries.at(seat).resources == rules::ResourceAmounts{treasury - 23, 14, 23},
           "Town income was lost or paid twice over save/resume");
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 5) throw std::invalid_argument("Expected phase, assets, slot and seat");
        play(argv[1], argv[2], argv[3], std::stoi(argv[4]));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
