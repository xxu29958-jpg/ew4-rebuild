// Produce isolated initial positions for the standard resume-world driver.
// Omit only this autonomous country's previously retained component.
#define main unused_observer52
#include "parents52-capture.cpp"
#undef main
#include <fstream>

int main(int argc, char** argv) try {
    if (argc != 4) return 2;
    const fs::path assets = argv[1], folder = argv[2], dest = argv[3];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d = content::read_combat_catalog(file).definitions;
    const auto cid = read_file_text(assets/"content-id.txt");
    std::string path, hash;
    unsigned key, arm;
    while (std::cin >> key >> path >> hash >> arm) {
        const auto bytes = tools::read_file(folder/path);
        if (sha(bytes) != hash || (arm != 1 && arm != 2)) return 3;
        const auto orig = persistence::decode_game_save(bytes, cid, d);
        auto g = orig.state;
        const auto seat = g.turn.current_country;
        auto& n = g.position.countries.at(seat);
        if (!n.ai_controlled || g.ai.submitted || g.ai.followup || g.battle.player_won ||
                g.turn.prompt != TurnPrompt::none) return 4;
        if (arm == 1) n.sector_posture_prior.clear();
        else n.observed_contacts.clear();
        const auto save = persistence::encode_game_save(g, orig.generation, d, orig.viewport);
        if (save == bytes || persistence::decode_game_save(save, cid, d).state != g ||
            random_state(g) != random_state(orig.state)) return 5;
        const auto output = dest/(std::to_string(key)+".ew4save");
        if (fs::exists(output)) return 6;
        std::ofstream f(output, std::ios::binary);
        f.write(reinterpret_cast<const char*>(save.data()), std::streamsize(save.size()));
        f.close();
        if (!f || tools::read_file(output) != save) return 7;
        std::cout << key << '\t' << seat << '\t' << g.battle.round << '\t' << arm << '\t'
                  << hash << '\t' << sha(save) << '\n';
    }
    return std::cin.eof() && std::cout ? 0 : 8;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
