// A named vacancy must have a destination, independent authority and a path.
// Each tuple starts from a fresh copy of the same end-of-seat observation.
// The two roles have separate visibility. This never advances the real clock.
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
#include <iostream>
#include <set>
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
struct Step {
    int side, source, target;
    std::uint64_t actor;
};
void check(bool ok) {
    if (!ok) throw std::logic_error("condition not available");
}
void write_path(std::span<const int> route) {
    if (route.empty()) std::cout << '-';
    int sep = 0;
    for (int x : route) {
        if (sep++) std::cout << ',';
        std::cout << x;
    }
}
void query(const runtime::GameState& state, const CombatDefinitions& defs, const Step& move, const Step& other) {
    const auto& b = state.position;
    CandidateDecision scope(move.side, true);
    auto mask = compute_theater_visibility(b, defs, move.side);
    for (int x : {move.source, move.target, other.source, other.target})
        check(is_tile_directly_visible(b, mask, x));
    check(commands_unit(b, move.side, move.source));
    check(b.tiles.at(other.source).unit && b.tiles.at(other.source).unit->identity == other.actor);
    check(!b.tiles.at(other.target).unit && b.tiles.at(other.source).force_country() == other.side);
    auto unit = b.tiles.at(move.source).unit.value();
    check(move.actor == unit.identity);
    begin_unit_turn(unit, defs, b.countries.at(move.side), state.battle.round);
    MovementOccupancy delta[2]{{other.source, {}}, {other.target, other.side}};
    for (bool vacated : {false, true}) {
        MovementQuery q{move.side, true, -1, mask};
        if (vacated) q.occupancy = delta;
        const auto search = query_movement(b, defs, move.source, unit, q);
        check(!search.capacity_reached);
        std::cout << "query\t" << move.actor << '\t' << vacated << '\t';
        write_path(search.path_to(move.target));
        std::cout << '\n';
    }
}
bool commit(runtime::GameState& state, const CombatDefinitions& defs, const Step& move, int branch) {
    auto& b = state.position;
    CandidateDecision scope(move.side, true);
    check(commands_unit(b, move.side, move.source));
    auto& unit = b.tiles.at(move.source).unit.value();
    check(unit.identity == move.actor);
    begin_unit_turn(unit, defs, b.countries.at(move.side), state.battle.round);
    auto mask = compute_theater_visibility(b, defs, move.side);
    check(is_tile_directly_visible(b, mask, move.source) && is_tile_directly_visible(b, mask, move.target));
    const auto step = execute_movement(b, defs, move.side, move.source, move.target, state.battle,
                                        state.battle_random, state.platform_random, false, &state.headquarters, mask);
    std::cout << "settled\t" << branch << '\t' << move.side << '\t' << move.actor << '\t' << move.source
              << '\t' << move.target << '\t' << int(step.status) << '\t';
    write_path(step.path);
    std::cout << '\n';
    if (step.status != MovementStatus::applied) return false;
    const auto& landing = b.tiles.at(move.target);
    check(landing.unit && landing.unit->identity == move.actor && landing.force_country() == move.side);
    return true;
}
}
int main(int argc, char** argv) try {
    if (argc != 3) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto data = persistence::decode_game_save(tools::read_file(argv[2]), read_text(assets / "content-id.txt"), defs);
    check(data.format_version == 29 && !data.state.battle.player_won && !data.state.ai.submitted);
    Step gate{}, a{}, b{};
    std::set<std::uint64_t> seen;
    for (auto* x : {&gate, &a, &b}) {
        check(bool(std::cin >> x->side >> x->actor >> x->source >> x->target));
        check(data.state.position.countries.at(x->side).ai_controlled && seen.insert(x->actor).second);
    }
    for (const auto& move : {a,b}) query(data.state, defs, move, gate);
    for (int i=0;i<2;++i) {
        auto next=data.state;
        if (commit(next,defs,gate,i)) {
            commit(next,defs,i ? b : a,i);
            commit(next,defs,i ? a : b,i);
        }
    }
    return 0;
} catch(const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
