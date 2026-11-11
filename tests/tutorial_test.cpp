#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/trade.hpp"
#include "runtime/new_game.hpp"
#include "runtime/tutorial.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void require(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    require(bool(input), "Cannot open tutorial test asset");
    std::ostringstream result;
    result << input.rdbuf();
    return result.str();
}
void fingerprint(const runtime::Tutorial &guide, const runtime::GameState &game, int selected,
                 const rules::CombatDefinitions &definitions) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (auto byte : persistence::encode_game_save(game, 1, definitions))
        hash = (hash ^ std::to_integer<unsigned char>(byte)) * 1099511628211ULL;
    std::cout << "state cursor=" << guide.cursor << " selected=" << selected << " hash=" << std::hex
              << std::setw(16) << std::setfill('0') << hash << std::dec << '\n';
}
int main(int argc, char **argv) {
    try {
        require(argc == 4, "Expected assets tutorial-index seed");
        const fs::path assets = argv[1];
        const int index = std::stoi(argv[2]);
        require(index == 1 || index == 2, "Unknown tutorial index");
        std::istringstream definitions(text(assets / "combat-catalog.txt"));
        const auto catalog = content::read_combat_catalog(definitions);
        const auto battle = reference::read_battle_data(
            tools::read_file(assets / ("tutorials" + std::to_string(index) + ".btl")),
            reference::PayloadKind::scenario);
        const auto world = reference::read_world_map(tools::read_file(assets / "europe.bin"));
        auto game = runtime::new_game(battle, world, catalog, text(assets / "content-id.txt"), 4, -1,
                                      static_cast<std::uint32_t>(std::stoul(argv[3])));
        runtime::prepare_battle_entry_random(game);
        (void)runtime::select_battle_music(game);
        std::istringstream script(text(assets / ("tutorial" + std::to_string(index) + ".txt")));
        auto guide = runtime::Tutorial::read(script);
        int selected = -1;
        guide.advance(game, selected);
        require(game.battle_random.state() == 100, "Tutorial did not seed the battle stream");
        fingerprint(guide, game, selected, catalog.definitions);
        std::optional<rules::MovementUndo> undo;
        std::string menu;
        int row = 0, grade = 0, last = -1;
        int moves = 0, attacks = 0, purchases = 0, trades = 0, undos = 0;
        for (int step = 0; !guide.finished && step < 300; ++step) {
            const auto wait = guide.waiting();
            const auto before = game;
            const auto cursor = guide.cursor;
            const int old_selection = selected;
            require(!guide.acknowledge("unknown", "", -9876, game, selected),
                    "Unexpected event advanced tutorial");
            require(game == before && selected == old_selection && guide.cursor == cursor,
                    "Rejected tutorial event modified state");
            std::string event = wait.name == "wait touch"    ? "touch"
                                : wait.name == "wait action" ? "ready"
                                : wait.name == "wait ui"     ? "ui"
                                                             : "area";
            const int country = game.turn.current_country;
            if (event == "area") {
                auto targets = selected < 0
                                   ? std::vector<int>{}
                                   : rules::attack_targets(game.position, catalog.definitions, selected);
                std::vector<int> destinations;
                if (selected >= 0 && game.position.tiles.at(selected).unit &&
                    game.position.tiles.at(selected).country == country)
                    destinations = rules::query_movement(game.position, catalog.definitions, selected,
                                                         {country, true, -1})
                                       .destinations;
                if (std::find(targets.begin(), targets.end(), wait.id) != targets.end()) {
                    auto result = rules::execute_attack(
                        game.position, catalog.definitions, {country, selected, wait.id, false}, game.battle,
                        game.headquarters, game.battle_random, game.platform_random);
                    require(result.status == rules::AttackStatus::applied, "Tutorial attack rejected");
                    undo.reset();
                    ++attacks;
                } else if (std::find(destinations.begin(), destinations.end(), wait.id) !=
                           destinations.end()) {
                    std::cout << "move " << selected << " -> " << wait.id << '\n';
                    auto result = rules::execute_movement(game.position, catalog.definitions, country,
                                                          selected, wait.id, game.battle, game.battle_random, game.platform_random,
                                                          false, &game.headquarters);
                    require(result.status == rules::MovementStatus::applied, "Tutorial movement rejected");
                    undo = result.undo;
                    selected = wait.id;
                    ++moves;
                } else {
                    if (undo && selected == undo->destination)
                        undo.reset();
                    selected = wait.id;
                }
            } else if (event == "ui") {
                if (wait.target == "btn_city" || wait.target == "btn_factory" ||
                    wait.target == "btn_defense" || wait.target == "btn_fortress" ||
                    wait.target == "btn_ship" || wait.target == "btn_training" ||
                    wait.target == "btn_upgrade") {
                    menu = wait.target;
                    row = 0;
                    grade = 0;
                    last = 0;
                } else if (wait.target == "lbox_unit" || wait.target == "lbox_defense") {
                    if (row == wait.row && wait.target == "lbox_unit")
                        grade = (grade + 1) % 3;
                    row = wait.row;
                } else if (wait.target == "winbtn_ok" || wait.target == "btn_done") {
                    int card = menu == "btn_city"       ? row * 3 + grade
                               : menu == "btn_defense"  ? 41 + row
                               : menu == "btn_fortress" ? 37 + row
                               : menu == "btn_ship"     ? 46
                               : menu == "btn_training" ? 45
                                                        : 44;
                    require(rules::execute_card_purchase(game.position, catalog.definitions, country, card,
                                                         selected)
                                .purchased,
                            "Tutorial purchase rejected");
                    undo.reset();
                    ++purchases;
                    last = card;
                } else if (wait.target == "btn_undo") {
                    require(undo && rules::undo_movement(game.position, catalog.definitions, country, *undo),
                            "Tutorial undo rejected");
                    selected = undo->source;
                    undo.reset();
                    ++undos;
                } else if (wait.target == "btn_buy_1" || wait.target == "btn_buy_3") {
                    require(rules::execute_trade(game.position, country, selected, 4,
                                                 wait.target == "btn_buy_1" ? 0 : 2),
                            "Tutorial trade rejected");
                    ++trades;
                }
            }
            require(
                guide.acknowledge(event, wait.target, event == "area" ? wait.id : wait.row, game, selected),
                "Expected tutorial event rejected");
            fingerprint(guide, game, selected, catalog.definitions);
        }
        require(guide.finished, "Tutorial did not reach its exit");
        // A following real scenario carries all 64 bits, not a timestamp or
        // the low 32 bits stored in some original multiplayer records.
        const auto following = reference::read_battle_data(tools::read_file(assets / "campaign1_01.btl"),
                                                           reference::PayloadKind::scenario);
        runtime::GameRandom carried{game.battle_random, game.platform_random};
        const auto next = runtime::new_game(following, world, catalog, game.content_id, 1, -1, carried);
        require(next.battle_random.state() == game.battle_random.state() &&
                next.platform_random.state() == game.platform_random.state(),
                "New scenario rewound tutorial streams");
        carried.battle.restore_state(0xfedcba9876543210ULL);
        const auto wide = runtime::new_game(following, world, catalog, game.content_id, 1, -1, carried);
        require(wide.battle_random.state() == 0xfedcba9876543210ULL &&
                carried.battle.state() == 0xfedcba9876543210ULL, "Scene entry truncated or mutated source RNG");
        std::cout << "counts moves=" << moves << " attacks=" << attacks << " purchases=" << purchases
                  << " trades=" << trades << " undos=" << undos << '\n';
        require(index == 1 ? moves == 3 && attacks == 1 && purchases == 4 && trades == 0 && undos == 1
                           : attacks == 3 && purchases == 2 && trades == 2 && undos == 0,
                "Tutorial did not execute its expected gameplay actions");
        const auto &resources = game.position.countries.at(game.turn.current_country).resources;
        std::cout << "Completed tutorial " << index << " moves=" << moves << " attacks=" << attacks
                  << " purchases=" << purchases << " trades=" << trades << " last-card=" << last
                  << " resources=" << resources.money << '/' << resources.industry << '/' << resources.food
                  << '\n';
        for (const auto invalid : {"EW4-TUTORIAL 1 1\n\"unknown\" -1 -1 0 0 0 0 \"\"\n",
                                   "EW4-TUTORIAL 1 1\n\"wait ui\" -1 -1 0 0 0 0 \"\"\n"}) {
            bool rejected = false;
            try {
                std::istringstream input(invalid);
                (void)runtime::Tutorial::read(input);
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            require(rejected, "Malformed script accepted");
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
