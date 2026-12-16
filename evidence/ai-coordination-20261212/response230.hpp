#pragma once
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_combat_forecast.hpp"
#include "rules/attack_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;
namespace {
std::string text(const fs::path& p) {
    const auto buf = tools::read_file(p);
    return {reinterpret_cast<const char*>(buf.data()), buf.size()};
}
void check(bool ok) {
    if (!ok) throw std::logic_error("response snapshot identity");
}
struct Step {
    int origin, landing, target;
    std::uint64_t id;
};
int validate(runtime::GameState& g, const CombatDefinitions& defs, int side, const Step& move,
             std::uint64_t expected) {
    auto& b = g.position;
    auto sight = compute_theater_visibility(b, defs, side);
    if (!commands_unit(b, side, move.origin) || !is_tile_directly_visible(b, sight, move.origin)) return 1;
    const auto& t = b.tiles.at(move.origin);
    if (!t.unit || t.unit->identity != move.id || t.force_country() != side) return 2;
    if (move.origin != move.landing) {
        if (!is_tile_directly_visible(b, sight, move.landing)) return 3;
        auto r = execute_movement(b, defs, side, move.origin, move.landing, g.battle, g.battle_random,
                                  g.platform_random, false, &g.headquarters, sight);
        if (r.status != MovementStatus::applied) return 4;
        sight = compute_theater_visibility(b, defs, side);
    }
    if (move.target < 0) return 0;
    const auto& dest = b.tiles.at(move.target);
    if (!dest.unit || dest.unit->identity != expected || dest.force_country() == side) return 5;
    if (!is_tile_directly_visible(b, sight, move.target)) return 6;
    const auto& src = b.tiles.at(move.landing);
    if (!commands_unit(b, side, move.landing) || !src.unit || src.unit->identity != move.id) return 7;
    const auto legal = attack_targets(b, defs, move.landing, sight);
    if (std::ranges::find(legal, move.target) == legal.end()) return 8;
    // Use the normal AI submission rule in ai_execution.cpp. Steady
    // attacks require a valid profile for this particular exchange.
    const bool steady = preferred_ai_attack(resolve_damage_exchange(b, defs, move.landing, move.target)).has_value();
    const auto a = execute_attack(b, defs, {side, move.landing, move.target, false, steady},
                                  g.battle, g.headquarters, g.battle_random, g.platform_random);
    return a.status == AttackStatus::applied ? 0 : 10 + static_cast<int>(a.status);
}

int tile_of(const CombatSnapshot& b, std::uint64_t who) {
    for (int i = 0; i < int(b.tiles.size()); ++i)
        if (b.tiles[i].unit && b.tiles[i].unit->identity == who) return i;
    return -1;
}
int hp(const CombatSnapshot& b, std::uint64_t who) {
    const int id = tile_of(b, who);
    return id < 0 ? 0 : b.tiles[id].unit->strength;
}
} // namespace
