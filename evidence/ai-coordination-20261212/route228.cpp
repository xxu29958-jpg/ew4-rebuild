// On a real handover, query a named formation's route with its actual view.
// Forecasting the departure of a visible obstruction creates no live command.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_oep_internal.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
std::string read_text(const fs::path& p) {
    const auto buf = tools::read_file(p);
    return {reinterpret_cast<const char*>(buf.data()), buf.size()};
}
void probe(const std::string& key, const runtime::GameState& state, const CombatDefinitions& d, int side,
           std::uint64_t id, int goal) {
    const auto& b = state.position;
    CandidateDecision scope(side, true);
    const auto vis = compute_theater_visibility(b, d, side);
    int src = -1;
    for (int i = 0; i < static_cast<int>(b.tiles.size()); ++i) {
        if (!is_tile_directly_visible(b, vis, i)) continue;
        const auto& u = b.tiles[i].unit;
        if (u && u->identity == id && commands_unit(b, side, i)) src = i;
    }
    if (src < 0 || !is_tile_directly_visible(b, vis, goal)) throw std::logic_error("outside observation");
    auto unit = b.tiles[src].unit.value();
    const auto predicted = oep_detail::unit_max_movement_value(d, unit);
    const auto fresh = refreshed_movement(unit, d);
    begin_unit_turn(unit, d, b.countries.at(side), state.battle.round);
    if (unit.movement != fresh) throw std::logic_error("refresh");
    const auto query = [&](int cleared, int override_budget, bool force) {
        MovementOccupancy entry{cleared, std::nullopt};
        MovementQuery q{side, true, override_budget, vis};
        if (cleared >= 0) q.occupancy = std::span{&entry, 1};
        const auto range = query_movement(b, d, src, unit, q);
        const auto route = range.path_to(goal);
        if (!force && route.empty()) return false;
        std::cout << key << '\t' << id << '\t' << src << '\t' << goal << '\t'
                  << int(unit.equipment) << '\t' << unit.turns_isolated << '\t' << unit.movement << '\t'
                  << predicted << '\t' << override_budget << '\t' << cleared << '\t'
                  << (cleared < 0 ? 0 : b.tiles[cleared].unit.value().identity) << '\t'
                  << range.capacity_reached << '\t' << range.destinations.size() << '\t';
        bool first = true;
        for (auto step : route) {
            if (!vis[step]) throw std::logic_error("unobserved step");
            if (!first) std::cout << ',';
            std::cout << step;
            first = false;
        }
        std::cout << (first ? "-" : "") << '\n';
        return !route.empty();
    };
    const bool reachable = query(-1, -1, true);
    if (unit.movement != predicted && predicted > 0) query(-1, predicted, true);
    if (!reachable) {
        for (int i = 0; i < static_cast<int>(b.tiles.size()); ++i) {
            if (src == i || !is_tile_directly_visible(b, vis, i) || !b.tiles[i].unit) continue;
            query(i, -1, i == goal);
        }
    }
}
}
int main(int argc, char** argv) try {
    static_assert(CandidateDecision::built);
    if (argc != 3) return 2;
    fs::path assets = argv[1], root = argv[2];
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(catalog).definitions;
    const auto content_id = read_text(assets / "content-id.txt");
    std::string key, file;
    int seat, goal;
    std::uint64_t id;
    std::cout << "key\tid\tfrom\tto\tgear\tisolated\tactual\tforecast\toverride\tdeparted\tunit"
                 "\tlimited\tstops\tpath\n";
    while (std::cin >> key >> file >> seat >> id >> goal) {
        const auto save = persistence::decode_game_save(tools::read_file(root / file), content_id, d);
        if (save.format_version != 29 || save.state.battle.player_won ||
            !save.state.position.countries.at(seat).ai_controlled) return 3;
        probe(key, save.state, d, seat, id, goal);
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch(const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
