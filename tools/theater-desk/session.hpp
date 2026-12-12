#pragma once
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "presentation/battle_motion.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_targets.hpp"
#include "rules/theater_belief.hpp"
#include "runtime/battle_messages.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace theater_desk {
using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;
static_assert(CandidateDecision::built, "This inspection client requires the integrated 1805 build");

inline std::string read_text(const fs::path& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Expected the local assets directory next to the executable");
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

inline bool contains(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

struct Session {
    fs::path root, slot;
    std::string content;
    CombatDefinitions defs;
    runtime::GameState game;
    std::uint64_t generation = 0;
    std::vector<std::uint8_t> visible;
    std::vector<int> moves, targets;
    int seat = -1, selected = -1, focus = -1;
    bool fast = true;
    std::wstring message;

    explicit Session(const fs::path& directory) : root(directory) {
        content = read_text(root / "assets/content-id.txt");
        std::istringstream catalog(read_text(root / "assets/combat-catalog.txt"));
        defs = content::read_combat_catalog(catalog).definitions;
    }

    bool human() const {
        return !game.battle.player_won && game.turn.current_country == seat && !game.ai.submitted &&
               !computer_turn(game.position, seat) && game.turn.prompt == TurnPrompt::none &&
               !runtime::pending_country_elimination(game);
    }
    void refresh() {
        visible = compute_theater_visibility(game.position, defs, seat);
        moves.clear();
        targets.clear();
        if (!human() || selected < 0 || !visible.at(selected) ||
            !commands_unit(game.position, seat, selected)) return;
        const auto& u = game.position.tiles[selected].unit;
        if (u && u->movement > 0 && u->morale != -3)
            moves = query_movement(game.position, defs, selected, {seat, true, -1, visible}).destinations;
        targets = attack_targets(game.position, defs, selected, visible);
    }
    void open(const fs::path& path) {
        fs::create_directories(path);
        auto data = persistence::load_game(path, content, defs);
        if (!data.saved && (data.interrupted_write_present || !data.diagnostics.empty()))
            throw std::runtime_error("No valid save. The previous files were preserved.");
        auto saved = data.saved ? std::move(*data.saved) :
            persistence::decode_game_save(tools::read_file(root / "challenge.ew4save"), content, defs);
        int human_seat = -1;
        for (auto& [id, nation] : saved.state.position.countries)
            if (!nation.ai_controlled) { human_seat = id; break; }
        if (human_seat < 0 || saved.state.battle.command_centers.empty())
            throw std::runtime_error("No theater assigned to the player");
        slot = path;
        seat = human_seat;
        generation = data.saved ? saved.generation : 0;
        game = std::move(saved.state);
        const auto& grid = game.position.grid;
        focus = game.battle.command_centers.at(game.position.player_sector);
        if (saved.viewport) {
            const int r = static_cast<int>(std::lround(saved.viewport->y / 54)) + 1;
            const int c = static_cast<int>(std::lround((saved.viewport->x + (r % 2 == 0 ? 32 : 0)) / 64));
            if (c >= 0 && c < grid.width && r >= 0 && r < grid.height) focus = r * grid.width + c;
        }
        selected = focus;
        message = data.recovered_from_corruption ? L"已从备用存档恢复" :
                  generation ? L"已读取上次进度" : L"已选中开局位置";
        refresh();
    }

    void save(const runtime::GameState& state) {
        const auto point = presentation::map_center(focus, state.position.grid.width);
        generation = persistence::save_game(slot, state, defs, generation, {},
                                           persistence::BattleViewport{point.x, point.y, 1});
    }
    void commit(runtime::GameState&& next) {
        save(next);
        game = std::move(next);
        refresh();
    }
    void click(int tile, bool inspect_only = false) {
        if (!human() || tile < 0 || !visible.at(tile)) return;
        const bool attack = contains(targets, tile);
        if (inspect_only || (!attack && !contains(moves, tile))) {
            selected = tile;
            message = L"选中地块 " + std::to_wstring(tile);
            refresh();
            return;
        }
        if (selected < 0 || !commands_unit(game.position, seat, selected)) return;
        auto next = game;
        if (attack) {
            const auto a = execute_attack(next.position, defs, {seat, selected, tile, false}, next.battle,
                                          next.headquarters, next.battle_random, next.platform_random);
            if (a.status != AttackStatus::applied) { message = L"攻击未获批准"; return; }
            runtime::present_action_dialogue(next, defs, a);
        } else {
            const auto m = execute_movement(next.position, defs, seat, selected, tile, next.battle,
                                           next.battle_random, next.platform_random, false, &next.headquarters);
            if (m.status != MovementStatus::applied) { message = L"移动未获批准"; return; }
            runtime::present_action_dialogue(next, defs, m);
        }
        const int source = selected;
        commit(std::move(next));
        if (!attack) { selected = tile; refresh(); }
        message = std::to_wstring(source) + (attack ? L"  攻击  " : L"  移动到  ") + std::to_wstring(tile);
    }
    void end_turn() {
        if (!human()) return;
        auto next = game;
        advance_battle_turn(next.position, defs, next.battle, next.turn, next.battle_random, &next.strategy_random);
        commit(std::move(next));
        message = L"各国行动中";
    }

    // Both paths use the client's queued rules, including prompt boundaries.
    void step() {
        if (human() || game.battle.player_won) return;
        if (game.turn.prompt != TurnPrompt::none)
            acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
        else if (!runtime::present_country_elimination(game)) {
            if (fast) runtime::advance_computer_batch(game, defs, AiPolicy::enhanced, 12);
            else runtime::advance_computer_play(game, defs, AiPolicy::enhanced);
        }
        if (human() || game.battle.player_won) {
            save(game);
            refresh();
            message = L"已自动保存";
        }
    }
};
} // namespace theater_desk
