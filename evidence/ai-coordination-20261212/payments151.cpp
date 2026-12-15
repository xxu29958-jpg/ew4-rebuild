// Settlement audit against saved states only. Never starts or advances the AI.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include <algorithm>

int main(int argc, char** argv) try {
    if (argc != 3) return 2;
    const fs::path assets = argv[1], saved = argv[2];
    std::istringstream catalog(read_file_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto cid = read_file_text(assets / "content-id.txt");
    std::string key, hash, ready, settled, path;
    while (std::cin >> key >> hash >> ready >> settled >> std::ws && std::getline(std::cin, path)) {
        const auto bytes = tools::read_file(fs::path(path));
        if (sha(bytes) != hash) throw std::runtime_error("source");
        auto start = persistence::decode_game_save(bytes, cid, defs);
        auto& s = start.state;
        for (int n = 0; s.turn.prompt != TurnPrompt::none; ++n) {
            if (n > 64) throw std::runtime_error("prompt");
            acknowledge_turn_prompt(s.position, defs, s.battle, s.turn, s.battle_random);
        }
        if (sha(persistence::encode_game_save(s, start.generation, defs, start.viewport)) != ready)
            throw std::runtime_error("ready");
        const auto end_bytes = tools::read_file(saved / (settled + ".ew4save"));
        if (sha(end_bytes) != settled) throw std::runtime_error("closed");
        const auto end = persistence::decode_game_save(end_bytes, cid, defs);
        const auto& after = end.state.position;
        const int actor = s.turn.current_country;
        const auto& from = s.position.countries.at(actor).resources;
        const auto& to = after.countries.at(actor).resources;
        std::cout << "B\t" << key << '\t' << actor << '\t' << end.state.turn.current_country
                  << '\t' << from.money << '\t' << from.industry << '\t' << from.food
                  << '\t' << to.money << '\t' << to.industry << '\t' << to.food << '\n';
        const auto& a = s.position.diplomatic_events;
        const auto& b = after.diplomatic_events;
        if (b.size() < a.size() || !std::equal(a.begin(), a.end(), b.begin()))
            throw std::runtime_error("event continuity");
        for (std::size_t i = a.size(); i < b.size(); ++i) {
            const auto& e = b[i];
            if (!e.aid_transferred.money && !e.aid_transferred.industry) continue;
            std::cout << "D\t" << key << '\t' << i << '\t' << e.actor_a << '\t' << e.actor_b
                      << '\t' << e.aid_transferred.money << '\t' << e.aid_transferred.industry << '\n';
        }
        for (int tile : formation_tiles(after, actor)) {
            const auto& u = after.tiles.at(tile).unit;
            if (u && u->industrial_replacements)
                std::cout << "U\t" << key << '\t' << u->identity << '\t' << u->command_sector
                          << '\t' << tile << '\t' << u->industrial_replacements << '\n';
        }
        std::cout << "F\t" << key << '\n';
    }
    return std::cin.eof() ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
