#include "file_bytes.hpp"
#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "rules/trade.hpp"
#include "runtime/item_inventory.hpp"
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using namespace ew4;
std::string read_text(const fs::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Cannot open test content");
    std::ostringstream out;
    out << input.rdbuf();
    return out.str();
}
int main(int argc, char** argv) {
    try {
        if (argc != 7 && argc != 5) throw std::invalid_argument("Expected card|trade assets before actual tile offer, or zero-funds assets input output");
        const fs::path assets = argv[2];
        std::istringstream input(read_text(assets / "combat-catalog.txt"));
        const auto catalog = content::read_combat_catalog(input);
        auto load = [&](const fs::path& path) {
            return persistence::decode_career_save(tools::read_file(path), read_text(assets / "content-id.txt"),
                read_text(assets / "profile-content-id.txt"), catalog.definitions).state;
        };
        auto expected = load(argv[3]);
        const std::string mode = argv[1];
        if (mode == "zero-funds") {
            if (argc != 5 || fs::exists(argv[4])) throw std::invalid_argument("New zero-funds fixture output required");
            auto original = expected;
            expected.battle->position.countries.at(expected.battle->turn.current_country).resources = {};
            const auto bytes = persistence::encode_career_save(expected, 1, catalog.definitions);
            std::ofstream output(argv[4], std::ios::binary);
            output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            output.close();
            if (!output || load(argv[4]) != expected) throw std::runtime_error("Fixture roundtrip differs");
            expected.battle->position.countries.at(expected.battle->turn.current_country).resources =
                original.battle->position.countries.at(original.battle->turn.current_country).resources;
            if (expected != original) throw std::runtime_error("Fixture altered unrelated state");
            std::cout << "Controlled QA fixture changes only current-country resources to zero\n";
            return 0;
        }
        if (argc != 7) throw std::invalid_argument("Purchase replay needs tile and offer");
        const auto actual = load(argv[4]);
        auto& battle = *expected.battle;
        const int tile = std::stoi(argv[5]), offer = std::stoi(argv[6]);
        bool applied;
        if (mode == "item")
            applied = runtime::use_inventory_item(expected, catalog.definitions, tile, offer);
        else if (mode == "trade")
            applied = rules::execute_trade(battle.position, battle.turn.current_country, tile, battle.battle.game_mode, offer);
        else if (mode == "card")
            applied = rules::execute_card_purchase(battle.position, catalog.definitions, battle.turn.current_country, offer, tile).purchased;
        else throw std::invalid_argument("Unknown comparison mode");
        if (!applied) throw std::runtime_error("Expected purchase was rejected");
        if (expected != actual) throw std::runtime_error("Whole career differs from purchase replay");
        std::cout << "Complete career matches " << mode << " tile=" << tile << " offer=" << offer
                  << "; resources, units, buildings, RNG, HQ and progression included\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
