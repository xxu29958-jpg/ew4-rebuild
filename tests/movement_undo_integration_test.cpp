#include "file_bytes.hpp"
#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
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
        if (argc != 7) throw std::invalid_argument("Expected mode assets before actual source destination");
        const fs::path assets = argv[2];
        std::istringstream input(read_text(assets / "combat-catalog.txt"));
        const auto catalog = content::read_combat_catalog(input);
        auto load = [&](const fs::path& path) {
            return persistence::decode_career_save(tools::read_file(path), read_text(assets / "content-id.txt"),
                read_text(assets / "profile-content-id.txt"), catalog.definitions).state;
        };
        auto expected = load(argv[3]);
        const auto actual = load(argv[4]);
        auto& battle = *expected.battle;
        const auto moved = rules::execute_movement(battle.position, catalog.definitions, battle.turn.current_country,
            std::stoi(argv[5]), std::stoi(argv[6]), battle.battle, battle.battle_random, battle.platform_random, false, &battle.headquarters);
        if (moved.status != rules::MovementStatus::applied || !moved.undo)
            throw std::runtime_error("Fixture movement is not undoable");
        const std::string mode = argv[1];
        if (mode == "--undo") {
            if (!rules::undo_movement(battle.position, catalog.definitions, battle.turn.current_country, *moved.undo))
                throw std::runtime_error("Fixture undo rejected");
        } else if (mode != "--move")
            throw std::invalid_argument("Unknown comparison mode");
        if (expected != actual) throw std::runtime_error("Whole career differs from movement/undo replay");
        std::cout << "Complete career matches " << mode.substr(2) << " replay; resources, units, owners, RNG and HQ included\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
