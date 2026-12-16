// Observe only the static map and opening local budget. A purchase on an
// occupied tile can instead debit the acting unit's command sector.
#include <bit>
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    const fs::path assets = argv[1];
    const auto cid = read_file_text(assets / "content-id.txt");
    std::istringstream catalog(read_file_text(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(catalog).definitions;
    std::string key, hash, path;
    int n = 0;
    while (std::cin >> key >> hash >> n) {
        if (n < 1 || n > 512) return 2;
        std::vector<int> sites(n);
        for (auto& t : sites) if (!(std::cin >> t)) return 2;
        if (!std::getline(std::cin >> std::ws, path)) return 2;
        auto bytes = tools::read_file(fs::path(path));
        if (sha(bytes) != hash) throw std::logic_error("input changed");
        const auto ref = persistence::decode_game_save(bytes, cid, d);
        const auto& g = ref.state;
        const auto& b = g.position;
        for (int t : sites) {
            const int s = site_sector(b, t);
            const auto funds = sector_funds(b, g.turn.current_country, s);
            std::cout << key << '\t' << t << '\t' << s << '\t' << funds.money
                      << '\t' << funds.industry << '\t' << b.city_industry << '\n';
        }
    }
    return std::cin.eof() && std::cout ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
