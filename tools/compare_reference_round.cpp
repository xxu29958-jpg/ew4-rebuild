#include "file_bytes.hpp"
#include "runtime/new_game.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;
template <class... T> void row(std::ostream &out, const std::string &key, T... values) {
    out << key;
    ((out << '\t' << values), ...);
    out << '\n';
}
template <class T> void sequence(std::ostream &out, const std::string &key, const T &values) {
    out << key;
    for (auto value : values)
        out << '\t' << value;
    out << '\n';
}
void snapshot(const runtime::GameState &state, const CombatDefinitions &definitions,
              const std::filesystem::path &path) {
    std::ofstream out(path);
    if (!out)
        throw std::runtime_error("Cannot write snapshot");
    row(out, "round", state.battle.round);
    row(out, "current", state.turn.current_country);
    row(out, "rng", state.battle_random.state());
    for (const auto &[id, c] : state.position.countries) {
        const auto key = "country/" + std::to_string(id) + "/";
        row(out, key + "resources", c.resources.money, c.resources.industry, c.resources.food);
        row(out, key + "flags", c.relationship_group, c.survival_mode, c.ai_controlled,
            c.elimination_reported, c.last_command_instant, c.turn_started, c.turn_flag78,
            c.capture_warning_issued, c.morale_pressure);
        sequence(out, key + "territory", c.territory_order);
        sequence(out, key + "cooldowns", c.card_cooldowns);
        sequence(out, key + "kills", c.kills_by_type);
        sequence(out, key + "armyTech", c.army_technology);
        if (!c.initial_commanders)
            throw std::runtime_error("Missing initial commander roster");
        sequence(out, key + "roster", *c.initial_commanders);
    }
    for (std::size_t id = 0; id < state.position.tiles.size(); ++id) {
        const auto &tile = state.position.tiles[id];
        if (!tile.active)
            continue;
        const auto key = "tile/" + std::to_string(id) + "/";
        row(out, key + "base", tile.country.value_or(-1), tile.fire);
        if (tile.construction) {
            const auto &b = *tile.construction;
            row(out, key + "building", b.type, b.level, b.capital_id, b.used, b.facility);
        }
        if (tile.installation)
            row(out, key + "installation", *tile.installation);
        if (!tile.unit)
            continue;
        const auto &u = *tile.unit;
        const auto &d = definitions.armies.at(u.definition_index);
        row(out, key + "definition", d.type, d.grade);
        row(out, key + "unit", u.strength, u.maximum_strength, u.movement, u.veteran_level,
            u.damage_experience, u.base_morale, u.morale_duration, u.morale, u.morale_situation, u.fire,
            u.objective, u.fort_cooldown, u.behavior, u.pending_behavior, u.behavior_round, u.death_event,
            u.facing_positive);
        row(out, key + "unitFlags", u.transported, u.attack_blocked, u.recovery_requested,
            u.attack_available_cached);
        if (u.commander) {
            const auto &c = *u.commander;
            row(out, key + "commander", c.definition_id, c.rank, c.nobility_rank, c.rank_experience,
                c.nobility_experience);
        }
    }
    if (!out)
        throw std::runtime_error("Snapshot write failed");
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 7)
            throw std::invalid_argument("Usage: ew4-compare-reference-round <assets> <original-save> "
                                        "<battle-rng> <platform-seed> <platform-draws> "
                                        "<new-output-directory>");
        const std::filesystem::path assets(argv[1]), output(argv[6]);
        if (std::filesystem::exists(output))
            throw std::invalid_argument("Output exists; preserve previous evidence");
        std::filesystem::create_directories(output);
        std::ifstream input(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto saved = reference::read_saved_battle(tools::read_file(argv[2]));
        if (saved.battle.header.map_id() != 1)
            throw std::invalid_argument("This witness supports the European fixture");
        const auto world = reference::read_world_map(tools::read_file(assets / "europe.bin"));
        runtime::GameState state;
        state.position = content::initialize_combat_snapshot(saved.battle, world, catalog);
        state.battle =
            content::initialize_battle_rules(saved.battle, saved.header.game_mode, saved.header.game_round);
        state.turn = content::initialize_battle_turn_cursor(saved);
        const auto &h = saved.battle.header;
        state.bounds = {h.origin_x(), h.origin_y(), h.origin_x() + h.width(), h.origin_y() + h.height()};
        state.battle_random.restore_state(std::stoull(argv[3]));
        state.platform_random = PlatformRandom(static_cast<std::uint32_t>(std::stoul(argv[4])));
        const auto draws = std::stoul(argv[5]);
        if (draws > 1000000)
            throw std::invalid_argument("Unbounded platform draw count");
        for (unsigned long i = 0; i < draws; ++i)
            state.platform_random.next();
        auto platform_witness = state.platform_random;
        snapshot(state, catalog.definitions, output / "before.tsv");
        std::ofstream commands(output / "commands.tsv");
        const auto initial_round = state.battle.round;
        advance_battle_turn(state.position, catalog.definitions, state.battle, state.turn,
                            state.battle_random);
        int ticks = 0;
        while (!state.battle.player_won &&
               state.position.countries.at(state.turn.current_country).ai_controlled) {
            if (++ticks > 10000)
                throw std::runtime_error("AI did not return to player");
            if (state.turn.prompt != TurnPrompt::none) {
                acknowledge_turn_prompt(state.position, catalog.definitions, state.battle, state.turn,
                                        state.battle_random);
            } else if (state.ai.submitted) {
                settle_ai_command(state.position, catalog.definitions, state.battle, state.turn,
                                  state.headquarters, state.ai, state.battle_random, state.platform_random);
            } else {
                report_next_elimination(state.position, state.battle, false);
                advance_ai_tick(state.position, catalog.definitions, state.battle, state.turn,
                                state.headquarters, state.ai, state.bounds, state.battle_random,
                                state.platform_random, false);
                if (state.ai.submitted) {
                    const auto &c = *state.ai.submitted;
                    row(commands, "command", c.country, static_cast<int>(c.kind), c.card, c.source, c.target,
                        c.offer, c.instant, state.battle_random.state());
                }
            }
        }
        if (state.battle.round != initial_round + 1)
            throw std::runtime_error("Expected exactly one round");
        snapshot(state, catalog.definitions, output / "after.tsv");
        std::ofstream consumed(output / "platform-consumed.tsv");
        int consumed_count = 0;
        while (platform_witness.state() != state.platform_random.state()) {
            if (++consumed_count > 10000)
                throw std::runtime_error("Platform stream diverged or was reseeded");
            row(consumed, "draw", platform_witness.next());
        }
        std::ofstream random(output / "next-platform.tsv");
        for (int i = 0; i < 10; ++i)
            row(random, "next", state.platform_random.next());
        commands.flush();
        consumed.flush();
        random.flush();
        if (!commands || !consumed || !random)
            throw std::runtime_error("Command or random witness write failed");
        std::cout << "Completed " << ticks << " AI ticks; original witness comparison still required\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
