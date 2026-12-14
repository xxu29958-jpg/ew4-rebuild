// Compare the two recorded Android routes. No commands, prompts or saves are issued.
#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "file_bytes.hpp"

#include <filesystem>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using namespace ew4;
std::string read_text(const fs::path& p) {
    const auto data = tools::read_file(p);
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

int main(int argc, char** argv) try {
    if (argc != 4) return 2;
    const fs::path catalog = argv[1], prior = argv[2], latest = argv[3];
    std::istringstream text(read_text(catalog / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(text).definitions;
    const auto id = read_text(catalog / "content-id.txt");
    std::cout << "name\tprevious_generation\tgeneration\tprevious_x\tprevious_y\tprevious_scale"
                 "\tx\ty\tscale\traw\tviewport\tstate\tbattle_rng\tplatform_rng\tstrategy_rng\treencoded\n";
    for (auto stage : {"r1relocated", "r2wait", "coldBefore", "r2ready", "r2attack", "r3wait", "r3ready"}) {
        const auto name = std::string(stage) + ".ew4save";
        const auto old_bytes = tools::read_file(prior / name);
        const auto bytes = tools::read_file(latest / name);
        const auto a = persistence::decode_game_save(old_bytes, id, defs);
        const auto b = persistence::decode_game_save(bytes, id, defs);
        if (a.format_version != 29 || b.format_version != 29 || !a.viewport || !b.viewport) return 3;
        const auto& x = a.state;
        const auto& y = b.state;
        const auto normalized = persistence::encode_game_save(y, a.generation, defs, a.viewport);
        std::cout << stage << '\t' << a.generation << '\t' << b.generation
                  << '\t' << a.viewport->x << '\t' << a.viewport->y << '\t' << a.viewport->scale
                  << '\t' << b.viewport->x << '\t' << b.viewport->y << '\t' << b.viewport->scale
                  << '\t' << (bytes == old_bytes) << '\t' << (a.viewport == b.viewport)
                  << '\t' << (x == y) << '\t' << (x.battle_random.state() == y.battle_random.state())
                  << '\t' << (x.platform_random.state() == y.platform_random.state())
                  << '\t' << (x.strategy_random.state() == y.strategy_random.state())
                  << '\t' << (normalized == old_bytes) << '\n';
        if (x != y || normalized != old_bytes ||
            persistence::encode_game_save(y, b.generation, defs, b.viewport) != bytes) return 4;
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
