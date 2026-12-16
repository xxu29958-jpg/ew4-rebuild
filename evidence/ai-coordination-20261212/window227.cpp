// Offline conditional mobility at the player's next handover. Each order
// starts from an unmodified save. Never progress turns or use as AI input.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <filesystem>
#include <set>
#include <vector>
#include <iostream>
#include <sstream>
#include <string_view>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
std::string load(const fs::path& path) {
    const auto bytes = tools::read_file(path);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
void examine(runtime::GameState& state, const CombatDefinitions& d, int side, std::uint64_t id, int to) {
    if (!id || state.battle.player_won || state.ai.submitted)
        throw std::logic_error("invalid comparison");
    auto& b = state.position;
    CandidateDecision scope(side, b.countries.at(side).ai_controlled);
    const auto& dest = b.tiles.at(to);
    const auto seen = compute_theater_visibility(b, d, side);
    int src = -1;
    for (int i = 0; i < static_cast<int>(b.tiles.size()); ++i) {
        const auto& u = b.tiles[i].unit;
        if (!u || u->identity != id) continue;
        if (src != -1) throw std::logic_error("ambiguous actor");
        src = i;
    }
    // True occupancy is recorded for auditing only. The rule call uses
    // the mover's own view and private copy of all settlement streams.
    const bool visible = is_tile_directly_visible(b, seen, to);
    std::cout << '\t' << state.battle.round << '\t' << state.turn.current_country
              << '\t' << side << '\t' << id << '\t' << src << '\t' << to << '\t' << visible
              << '\t' << dest.country.value_or(-1) << '\t' << dest.force_country().value_or(-1)
              << '\t' << (dest.unit ? dest.unit->identity : 0)
              << '\t' << (dest.construction ? int(dest.construction->type) : -1);
    if (src == -1 || !commands_unit(b, side, src) || !visible || src == to) {
        std::cout << "\t-\t-\t-\t-\t-\n";
        return;
    }
    auto& u = b.tiles.at(src).unit.value();
    const int hp = u.strength;
    begin_unit_turn(u, d, b.countries.at(side), state.battle.round);
    const auto result = execute_movement(b, d, side, src, to, state.battle, state.battle_random,
                                         state.platform_random, false, &state.headquarters, seen);
    const auto& arrival = b.tiles.at(to); // settlement can replace the entire board
    if (result.status == MovementStatus::applied &&
        (!arrival.unit || arrival.unit->identity != id || !commands_unit(b, side, to)))
        throw std::logic_error("unsettled arrival");
    std::cout << '\t' << hp << '\t' << int(result.status) << '\t' << result.territory_changes.size()
              << '\t' << arrival.country.value_or(-1) << '\t' << (arrival.unit ? arrival.unit->identity : 0) << '\n';
}
}

int main(int argc, char** argv) try {
    static_assert(CandidateDecision::built);
    const bool joint = argc == 4 && std::string_view(argv[3]) == "--joint";
    if (!joint && argc != 3) return 2;
    const fs::path assets = argv[1], root = argv[2];
    std::istringstream file(load(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(file).definitions;
    const auto cid = load(assets / "content-id.txt");
    std::string key, path;
    int side, to;
    std::uint64_t id;
    std::cout << "key\tround\tcurrent\tside\tid\tsrc\tto\tvisible\thost\tforce\toccupant\tsite"
                 "\thp\tstatus\tclaims\tafter_host\tarrival\n";
    while (std::cin >> key >> path >> side) {
        const auto data = persistence::decode_game_save(tools::read_file(root / path), cid, d);
        if (data.format_version != 29) throw std::logic_error("unexpected save");
        int n = 1;
        if (joint && (!(std::cin >> n) || n < 2 || n > 5)) return 2;
        std::vector<std::pair<std::uint64_t, int>> steps;
        std::set<std::uint64_t> units;
        for (int i = 0; i < n; ++i) {
            if (!(std::cin >> id >> to) || !id || !units.insert(id).second) return 2;
            steps.emplace_back(id, to);
        }
        std::sort(steps.begin(), steps.end());
        int index = 0;
        do {
            auto state = data.state;
            for (const auto& [unit, destination] : steps) {
                std::cout << key;
                if (joint) std::cout << '-' << index;
                examine(state, d, side, unit, destination);
            }
            ++index;
        } while (std::next_permutation(steps.begin(), steps.end()));
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
