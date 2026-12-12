#include "file_bytes.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/new_game.hpp"

#include <algorithm>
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
        if (argc < 7 || argc > 9)
            throw std::invalid_argument("Usage: ew4-compare-reference-round <assets> <original-save> "
                                        "<battle-rng> <platform-seed> <platform-draws> "
                                        "<new-output-directory> [classic|enhanced [classic|steady]]");
        const std::string policy_name = argc >= 8 ? argv[7] : "classic";
        const std::string edition = argc == 9 ? argv[8] : "classic";
        if (edition != "classic" && edition != "steady" && edition != "revised") throw std::invalid_argument("Unknown combat rules");
        if (policy_name != "classic" && policy_name != "enhanced")
            throw std::invalid_argument("Unknown AI policy");
        const auto policy = policy_name == "enhanced" ? AiPolicy::enhanced : AiPolicy::classic;
        const std::filesystem::path assets(argv[1]), output(argv[6]);
        if (std::filesystem::exists(output))
            throw std::invalid_argument("Output exists; preserve previous evidence");
        std::filesystem::create_directories(output);
        std::ifstream input(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto saved = reference::read_saved_battle(tools::read_file(argv[2]));
        const auto world_file = assets / reference::classic_world_map_filename(saved.battle.header.map_id());
        const auto world = reference::read_world_map(tools::read_file(world_file));
        runtime::GameState state;
        state.position = content::initialize_combat_snapshot(saved.battle, world, catalog);
        state.position.ruleset = edition != "classic" ? BattleRuleset::steady : BattleRuleset::classic;
        state.battle =
            content::initialize_battle_rules(saved.battle, saved.header.game_mode, saved.header.game_round);
        state.turn = content::initialize_battle_turn_cursor(saved);
        if (state.position.countries.at(state.turn.current_country).ai_controlled)
            throw std::invalid_argument("Start the round witness at a player handoff");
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
        std::ofstream exchanges(output / "combat.tsv");
        row(exchanges, "event", "country", "source", "target", "loss_attacker", "loss_defender", "countered",
            "attacker_killed", "defender_killed", "side_tile", "side_loss");
        row(commands, "EW4-SUBMISSIONS", 2);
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
                const auto command = *state.ai.submitted;
                int attacker_hp = 0, defender_hp = 0, side_hp = 0;
                if (command.kind == AiCommandKind::attack || command.kind == AiCommandKind::steady_attack) {
                    attacker_hp = state.position.tiles.at(command.source).unit.value().strength;
                    defender_hp = state.position.tiles.at(command.target).unit.value().strength;
                    const int side = rocket_splash_tile(state.position.grid, command.source, command.target);
                    if (side >= 0 && state.position.tiles[side].unit) side_hp = state.position.tiles[side].unit->strength;
                }
                const auto settled = settle_ai_command(state.position, catalog.definitions, state.battle, state.turn,
                    state.headquarters, state.ai, state.battle_random, state.platform_random, policy);
                if (const auto* movement = std::get_if<MovementResult>(&settled.action))
                    runtime::present_action_dialogue(state, catalog.definitions, *movement);
                else if (const auto* attack = std::get_if<AttackResult>(&settled.action)) {
                    if (attack->status != AttackStatus::applied)
                        throw std::runtime_error("Submitted attack did not settle");
                    const auto& hit = attack->main_damage;
                    row(exchanges, "attack", command.country, command.source, command.target,
                        std::min(attacker_hp, hit.damage_to_attacker), std::min(defender_hp, hit.damage_to_defender),
                        hit.counterattack_rolls.count > 0, hit.damage_to_attacker >= attacker_hp,
                        hit.damage_to_defender >= defender_hp, attack->side_tile.value_or(-1),
                        std::min(side_hp, attack->side_damage));
                    runtime::present_action_dialogue(state, catalog.definitions, *attack);
                }
            } else {
                if (runtime::present_country_elimination(state)) continue;
                advance_ai_tick(state.position, catalog.definitions, state.battle, state.turn,
                                state.headquarters, state.ai, state.bounds, state.battle_random,
                                state.platform_random, false, policy);
                if (state.ai.submitted) {
                    const auto &c = *state.ai.submitted;
                    const auto group = state.position.countries.at(c.country).relationship_group;
                    row(commands, "command", c.country, group, static_cast<int>(c.kind), c.card, c.source,
                        c.target, c.offer, c.instant, state.battle_random.state());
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
        exchanges.flush();
        consumed.flush();
        random.flush();
        if (!commands || !exchanges || !consumed || !random)
            throw std::runtime_error("Command or random witness write failed");
        std::cout << "Completed " << ticks << " AI ticks; original witness comparison still required\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
