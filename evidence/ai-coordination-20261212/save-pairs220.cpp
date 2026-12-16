// Offline comparison of save files. No advance, prompt handling or mutation of input files.
#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "file_bytes.hpp"
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace ew4;

static std::string read_text(const fs::path& p) {
    const auto bytes = tools::read_file(p);
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

int main(int argc, char** argv) {
    if (argc < 4 || argc % 2) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto definitions = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(assets / "content-id.txt");
    bool ok = true;
    std::cout << "pair\traw\tstate\tposition\tturn\tbattle\tplatform\tstrategy\tviewport\told_view_rebuilds\tnew_view_rebuilds\n";
    for (int i = 2; i < argc; i += 2) {
        const auto old_bytes = tools::read_file(argv[i]);
        const auto new_bytes = tools::read_file(argv[i + 1]);
        const auto old_save = persistence::decode_game_save(old_bytes, id, definitions);
        const auto new_save = persistence::decode_game_save(new_bytes, id, definitions);
        if (old_save.format_version != 29 || new_save.format_version != 29 ||
            old_save.generation != new_save.generation) return 3;
        const auto& a = old_save.state;
        const auto& b = new_save.state;
        const auto restore_old = persistence::encode_game_save(b, new_save.generation, definitions, old_save.viewport);
        const auto restore_new = persistence::encode_game_save(a, old_save.generation, definitions, new_save.viewport);
        ok = ok && a == b && restore_old == old_bytes && restore_new == new_bytes;
        std::cout << i / 2 << '\t' << (old_bytes == new_bytes) << '\t' << (a == b)
                  << '\t' << (a.position == b.position) << '\t' << (a.turn == b.turn)
                  << '\t' << (a.battle_random.state() == b.battle_random.state())
                  << '\t' << (a.platform_random.state() == b.platform_random.state())
                  << '\t' << (a.strategy_random.state() == b.strategy_random.state())
                  << '\t' << (old_save.viewport == new_save.viewport)
                  << '\t' << (restore_old == old_bytes) << '\t' << (restore_new == new_bytes) << '\n';
    }
    return ok ? 0 : 1;
}
