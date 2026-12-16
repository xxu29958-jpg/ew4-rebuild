// Map only specified own identities, from a stationary archived pre-review input.
// No cold planning, belief update, world roll, enemy query, settling or output save.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
std::string text252(const fs::path& f) {
    const auto b = tools::read_file(f);
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}
int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("assets");
    const fs::path assets = argv[1];
    std::istringstream catalog(text252(assets/"combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content_id = text252(assets/"content-id.txt");
    std::string key, file;
    int seat, round, count;
    while (std::cin >> key >> seat >> round >> count) {
        std::vector<std::uint64_t> ids;
        for (int i=0; i<count; ++i) {
            std::uint64_t id=0;
            if (!(std::cin>>id) || !id) throw std::invalid_argument("identity");
            ids.push_back(id);
        }
        if (!std::getline(std::cin>>std::ws,file)) throw std::invalid_argument("file");
        const auto orig=persistence::decode_game_save(tools::read_file(file),content_id,defs);
        const auto& g=orig.state;
        const auto& b=g.position;
        if (g.turn.current_country!=seat || g.battle.round!=round || g.ai.submitted)
            throw std::runtime_error("wrong turn");
        for (const auto id:ids) {
            int pos=-1, sector=-1, auth=0;
            for (int tile:formation_tiles(b,seat)) {
                const auto& t=b.tiles.at(tile);
                if (!t.unit || t.unit->identity!=id) continue;
                if (pos!=-1 || t.force_country()!=seat) throw std::runtime_error("owner");
                pos=tile;
                sector=t.unit->command_sector;
                auth=commands_unit(b,seat,tile);
            }
            std::cout << key << ' ' << id << ' ' << seat << ' ' << pos << ' ' << sector << ' '
                      << auth << ' ' << orig.format_version << '\n';
        }
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
