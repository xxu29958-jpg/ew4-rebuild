#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/new_game.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    require(bool(input), "Missing input");
    std::ostringstream result;
    result << input.rdbuf();
    return result.str();
}
int main(int argc, char **argv) {
    try {
        require(argc >= 4, "Expected mode assets before [actual action args]");
        const std::string mode = argv[1];
        const fs::path assets = argv[2];
        std::istringstream definitions(text(assets / "combat-catalog.txt"));
        const auto catalog = content::read_combat_catalog(definitions);
        const auto pack = text(assets / "content-id.txt"), profile = text(assets / "profile-content-id.txt");
        const auto &defs = catalog.definitions;
        auto load = [&](const fs::path &path) {
            return persistence::decode_career_save(tools::read_file(path), pack, profile, defs).state;
        };
        auto expected = load(argv[3]);
        require(expected.battle.has_value(), "Active battle required");
        auto &game = *expected.battle;
        if (mode == "fixture") {
            require(argc == 6 && !fs::exists(argv[4]), "Fixture output must be new; requires tavern tile");
            const int target = std::stoi(argv[5]);
            const auto found = std::find_if(game.battle.taverns.begin(), game.battle.taverns.end(),
                [target](const auto &tavern) { return tavern.tile == target; });
            require(found != game.battle.taverns.end() && found->count > 1, "Fixture requires existing offers");
            auto &tile = game.position.tiles.at(target);
            require(tile.country == game.turn.current_country && tile.unit.has_value(), "Own occupied tavern required");
            require(!tile.unit->commander || !tile.unit->commander->headquarters_owned, "Protect HQ commander");
            rules::attach_scenario_commander(*tile.unit, defs, -1);
            const auto &offer = found->offers[0];
            game.battle.round = offer.available_round;
            auto &resources = game.position.countries.at(game.turn.current_country).resources;
            resources.money = offer.money;
            resources.industry = offer.industry;
            game.headquarters.medals = offer.medals;
            require(rules::can_purchase_tavern_commander(game.position, game.battle, game.headquarters, target, 0),
                    "Fixture first offer must be purchasable");
            const auto bytes = persistence::encode_career_save(expected, 1, defs);
            std::ofstream output(argv[4], std::ios::binary);
            output.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            require(bool(output), "Fixture write failed");
            std::cout << "Controlled tavern UI fixture: original offers unchanged; commander removed, round and balances set. Not natural play.\n";
            return 0;
        }
        if (mode == "inspect") {
            std::cout << "round " << game.battle.round << " country " << game.turn.current_country << '\n';
            for (const auto &tavern : game.battle.taverns) {
                const auto &tile = game.position.tiles.at(tavern.tile);
                std::cout << "tile " << tavern.tile << " owner " << tile.country.value_or(-1)
                          << " unit " << bool(tile.unit) << " commander "
                          << (tile.unit && tile.unit->commander ? tile.unit->commander->definition_id : -1)
                          << " offers " << tavern.count << '\n';
                for (int i = 0; i < tavern.count; ++i) {
                    const auto &offer = tavern.offers[i];
                    std::cout << i << ": " << offer.commander << " costs " << offer.money << ','
                              << offer.industry << ',' << offer.medals << " round " << offer.available_round
                              << " eligible " << rules::can_purchase_tavern_commander(game.position,
                                  game.battle, game.headquarters, tavern.tile, i) << '\n';
                }
            }
            return 0;
        }
        require(mode == "compare" && argc >= 6, "Unknown mode");
        const std::string action = argv[5];
        if (action == "entry") {
            runtime::prepare_battle_entry_random(game);
            runtime::restore_battle_entry_units(game, defs);
            runtime::select_battle_music(game);
        }
        else if (action == "purchase") {
            require(argc == 8, "Purchase requires tile and offer");
            const int tile = std::stoi(argv[6]), index = std::stoi(argv[7]);
            const auto original = expected;
            const auto offers = game.battle.taverns;
            const auto found = std::find_if(offers.begin(), offers.end(),
                [tile](const auto &tavern) { return tavern.tile == tile; });
            require(found != offers.end() && index >= 0 && index < found->count, "Expected offer missing");
            const auto offer = found->offers[index];
            const auto before = game.position.countries.at(game.turn.current_country).resources;
            const auto medals = game.headquarters.medals;
            require(rules::execute_tavern_purchase(game.position, defs, game.battle, game.headquarters, tile, index),
                    "Expected purchase rejected");
            const auto after = game.position.countries.at(game.turn.current_country).resources;
            require(after.money == before.money - offer.money && after.industry == before.industry - offer.industry &&
                        after.food == before.food && game.headquarters.medals == medals - offer.medals,
                    "Purchase did not deduct precisely the advertised human prices");
            require(game.position.tiles.at(tile).unit->commander->definition_id == offer.commander,
                    "Wrong commander assigned");
            require(game.battle_random.state() == original.battle->battle_random.state() &&
                        game.platform_random.state() == original.battle->platform_random.state(),
                    "Recruitment unexpectedly consumed randomness");
        } else require(action == "same", "Unknown action");
        require(expected == load(argv[4]), "Complete career differs from inspection/purchase expectation");
        std::cout << "Complete career matches " << action << "; battle, offer order, HQ, progression and both RNG streams included\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
