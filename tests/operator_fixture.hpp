#pragma once
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_oep_internal.hpp"
#include "rules/ai_surge_execution.hpp"
#include "rules/attack_targets.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/territory.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace operator_test {
using namespace ew4;
using namespace ew4::rules;
using namespace ew4::rules::oep_detail;
inline void expect(bool yes, const char* message) { if (!yes) throw std::runtime_error(message); }

inline CombatDefinitions definitions() {
    CombatDefinitions d;
    d.armies = {
        {0, ArmyCategory::infantry, 0, 5, 15, 0, 1, 1, 100, 4, 2},
        {6, ArmyCategory::cavalry, 0, 5, 15, 1, 1, 1, 100, 4, 2},
        {11, ArmyCategory::artillery, 0, 2, 4, 2, 2, 2, 100, 4, 2},
        {14, ArmyCategory::navy, 0, 8, 18, 2, 1, 2, 100, 4, 2},
        {20, ArmyCategory::fort, 0, 5, 5, 0, 1, 2, 100, 0, 0}};
    for (std::size_t k = 0; k < d.armies.size(); ++k)
        d.army_sets["others"][{d.armies[k].type, 0}] = {k};
    d.terrain_movement = {{0,2},{1,1}};
    d.terrain_type_by_id = {{0,0},{1,1}};
    d.terrain_penalties = {{0,{}},{1,{}}};
    d.installation_penalties = {{0,{}},{1,{}},{2,{}}};
    d.construction_avoid[0] = {0,0,0,0,0,0};
    d.construction_supply[0] = {10,10,10,10,10,10};
    d.construction_income[0] = {{0,0,0},{0,0,0}};
    d.construction_maximum_level[0] = 2;
    d.construction_recruits[0].resize(2);
    for (int id=37; id<=46; ++id)
        d.cards[id]={id<41 ? CardKind::fortress : id<44 ? CardKind::installation : CardKind::special,
                     -1,0,1000,1000,1};
    d.ai_ablation.operator_trial = {0,3};
    return d;
}

struct Fixture {
    CombatDefinitions defs = definitions();
    runtime::GameState g{};
    std::vector<std::uint8_t> vis;
    SurgeIntent intent{};
    Fixture(bool cavalry = false, bool artillery = true) {
        g.content_id = "v35-tier1-7x5";
        auto& board = g.position;
        board.grid = {7, 5, false};
        board.tiles.resize(35);
        board.city_industry = board.dynamic_battlefield = true;
        board.player_sector = 0;
        board.geographic_sectors.assign(35, 0);
        board.ruleset = BattleRuleset::steady;
        for (int c = 0; c < 2; ++c) {
            auto& n = board.countries[c];
            n.relationship_group = c + 1;
            n.ai_controlled = c == 0;
            n.name = c ? "aus" : "fra";
            n.army_country_name = "others";
            n.survival_mode = 2;
            n.resources = {0,0,100};
        }
        for (int tile : {3, 9, 15, 16, 17, 34}) {
            auto& cell = board.tiles[tile];
            cell.active = true;
            cell.terrain_id = 0;
            cell.movement_cost = 2;
            const int owner = tile == 17 || tile == 34 ? 1 : 0;
            cell.country = owner;
            board.countries[owner].territory_order.push_back(tile);
        }
        for (int t = 0; t < 35; ++t) {
            if (!board.tiles[t].country) board.tiles[t].active = false;
        }
        board.diplomacy[{0,1}].status = DiplomaticStatus::war;
        board.tiles[17].construction = ConstructionSnapshot{0,1,-1,false,0,0,50,100};
        g.turn.current_country = 0;
        g.battle.game_mode = 2;
        g.battle.round = 1;
        g.battle.round_limit = 30;
        g.battle.victory_mode = 1;
        g.battle.command_centers = {17};
        g.bounds = {0,0,7,5};
        g.battle_random.restore_state(1823);
        g.strategy_random.seed(44);
        auto add = [&](int tile, std::size_t kind, int hp) {
            CombatUnitSnapshot u{};
            u.identity = allocate_unit_identity(board);
            u.definition_index = kind; u.strength = hp; u.maximum_strength = 100;
            u.command_sector = 0; u.movement = defs.armies[kind].movement;
            board.tiles[tile].unit = u;
            return u.identity;
        };
        const auto e = add(15,0,100), v = add(16,cavalry ? 1U : 0U,100);
        const auto defender = add(17,0,40);
        add(34,4,100);
        const auto p = artillery ? add(3,2,100) : 0;
        intent = {0,1,0,17,16,defender,v,e,p};
        vis = compute_theater_visibility(board, defs, 0);
        expect(board.grid.distance(3,17) == 2 && board.grid.distance(16,9) == 1 &&
               board.grid.distance(9,17) == 1 && vis[17], "7x5 geometry or visibility");
    }
    SurgeBoard view() const { return {g.position,defs,0,g.battle.round,vis}; }
    void bind() {
        // Mirror the two v28 assignments used by the committed COA for isolated predicate tests.
        auto& n = g.position.countries.at(0);
        TheaterDirective d;
        d.target=17; d.sector=0; d.committed_round=d.reviewed_round=1;
        d.assigned_reserves={intent.vanguard,intent.reserve};
        if (intent.prep) d.assigned_reserves.push_back(intent.prep);
        n.theater_directives.emplace(0,d);
        n.front.target=17; n.front.sector=0; n.front.issued_round=n.front.reviewed_round=1;
        n.front.reserve_unit=intent.reserve; n.front.reserve_city=17;
        n.observed_contacts[intent.defender] = {1,17,40,1};
    }
    void cleared() {
        bind();
        auto& b = g.position;
        b.tiles[17].unit.reset();
        b.tiles[9].unit = std::move(b.tiles[16].unit);
        b.tiles[16].unit.reset();
        b.countries.at(0).theater_directives.at(0).reserve_departures[intent.vanguard] = 16;
    }
    std::vector<std::byte> bytes() const { return persistence::encode_game_save(g,1,defs); }
};
inline AiTickResult tick(runtime::GameState& g, const CombatDefinitions& d, bool instant) {
    return advance_ai_tick(g.position,d,g.battle,g.turn,g.headquarters,g.ai,g.bounds,g.battle_random,
                           g.platform_random,instant,AiPolicy::enhanced,&g.strategy_random);
}
inline AiCommandResult settle(runtime::GameState& g, const CombatDefinitions& d) {
    return settle_ai_command(g.position,d,g.battle,g.turn,g.headquarters,g.ai,g.battle_random,g.platform_random);
}
inline runtime::GameState cold(const runtime::GameState& g, const CombatDefinitions& d) {
    const auto bytes = persistence::encode_game_save(g,1,d);
    auto saved = persistence::decode_game_save(bytes,g.content_id,d);
    if (saved.state != g) {
        const auto& s=saved.state;
        std::cerr << "cold diff position=" << (s.position!=g.position) << " tiles=" << (s.position.tiles!=g.position.tiles)
                  << " countries=" << (s.position.countries!=g.position.countries) << " battle=" << (s.battle!=g.battle)
                  << " ai=" << (s.ai!=g.ai) << " turn=" << (s.turn!=g.turn)
                  << " rng=" << (s.battle_random.state()!=g.battle_random.state())
                  << (s.platform_random.state()!=g.platform_random.state()) << (s.strategy_random.state()!=g.strategy_random.state())
                  << " submitted=" << bool(g.ai.submitted) << " guard=" << (g.ai.submitted && g.ai.submitted->entry_guard.has_value())
                  << " restored=" << (s.ai.submitted && s.ai.submitted->entry_guard.has_value()) << '\n';
    }
    expect(saved.format_version == persistence::current_game_format && saved.state == g, "cold state mismatch");
    return std::move(saved.state);
}
inline ClusterContext cluster(const Fixture& f, const TheaterBeliefState& belief, bool prepare_entry = true) {
    ClusterContext ctx;
    const auto& board = f.g.position;
    const auto& order = board.countries.at(0).front;
    auto scan = scan_board_tactically(board,f.defs,0,f.g.bounds,f.vis,&belief);
    auto tiers = classify_unit_tiers_with_scan(board,f.defs,0,f.g.bounds,&order,f.vis,scan);
    expect(build_cluster_context(board,f.defs,0,f.g.bounds,&order,f.vis,scan,tiers,16,false,{},ctx),"cluster");
    build_root_potential(ctx,board,f.defs,1,&order,f.vis,&belief);
    if (prepare_entry) prepare_surge_seed(ctx,board,f.defs,1,&order,f.vis,{});
    return ctx;
}
} // namespace operator_test
