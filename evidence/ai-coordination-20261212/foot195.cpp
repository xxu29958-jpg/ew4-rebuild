// Read two saved handoffs into detached values. No further turns or file writes.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include <algorithm>
#include <set>

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_file_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto cid = read_file_text(assets / "content-id.txt");
    const auto read = [&](const std::string& digest, const std::string& path) {
        const auto bytes = tools::read_file(fs::path(path));
        if (sha(bytes) != digest) throw std::logic_error("wrong handoff");
        return persistence::decode_game_save(bytes, cid, defs).state;
    };
    int group, owner;
    std::string a, b, first, second;
    while (std::cin >> group >> owner >> a >> b >> std::ws &&
           std::getline(std::cin, first, '\t') && std::getline(std::cin, second)) {
        const auto original = read(a, first);
        auto copy = read(b, second);
        const auto& position = original.position;
        auto& board = copy.position;
        if (position.tiles.size() != board.tiles.size()) throw std::logic_error("layout");
        const bool equal = original == copy;
        board.countries.at(owner).theater_directives = position.countries.at(owner).theater_directives;
        const bool orders = original == copy;
        std::multiset<std::uint64_t> left, right;
        std::ostringstream ids;
        for (std::size_t i = 0; i < board.tiles.size(); ++i) {
            const auto& x = position.tiles[i].unit;
            auto& y = board.tiles[i].unit;
            if (!x || !y || x->identity == y->identity) continue;
            left.insert(x->identity);
            right.insert(y->identity);
            ids << '\t' << i << '\t' << x->identity << '\t' << y->identity;
            y->identity = x->identity;
        }
        std::cout << group << '\t' << equal << '\t' << orders << '\t'
                  << (left == right && original == copy) << ids.str() << '\n';
    }
    return std::cin.eof() ? 0 : 3;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
