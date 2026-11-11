#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "persistence/save_store.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/new_game.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
std::string text(const fs::path& path) {
    std::ifstream input(path); require(bool(input), "Missing test input");
    std::ostringstream out; out << input.rdbuf(); return out.str();
}
void verify_reference(const fs::path& path) {
    std::istringstream rows(text(path));
    int diplomacy = 0, rosters = 0;
    for (std::string line; std::getline(rows, line);) {
        std::istringstream in(line); char type; in >> type;
        if (type == 'D') {
            int kind, ai, instant, speaker, current, accepted, next, first, second;
            unsigned seed;
            in >> kind >> ai >> instant >> speaker >> current >> seed >> accepted >> next >> first >> second;
            require(bool(in), "Incomplete original diplomacy observation");
            rules::CombatSnapshot position{};
            position.countries.emplace(0, rules::CombatCountrySnapshot{});
            position.countries.emplace(1, rules::CombatCountrySnapshot{});
            position.countries.at(0).last_command_instant = instant != 0;
            auto& country = position.countries.at(1);
            country.ai_controlled = ai != 0;
            country.initial_commanders->front() = speaker;
            rules::PlatformRandom random(seed);
            const auto quote = rules::diplomacy_quote(position, 1,
                current < 0 ? std::nullopt : std::optional<int>{current}, kind, random);
            require(quote.has_value() == (accepted != 0), "Diplomacy gate differs from original");
            if (quote) {
                require(quote->commander == speaker && quote->country == 1 && quote->variant == first % 4 + 1,
                        "Diplomacy sampled value differs from original rand");
                require(static_cast<int>(quote->kind) == kind + 3, "Diplomacy kind mapping differs");
            }
            require(random.next() == next, "Diplomacy shared random cursor differs from original");
            ++diplomacy;
        } else if (type == 'C') {
            int test, count; in >> test >> count;
            (void)test;
            rules::CombatSnapshot position{}; rules::CombatDefinitions definitions;
            position.countries.emplace(0, rules::CombatCountrySnapshot{});
            for (int i = 0; i < count; ++i) {
                int rank; in >> rank;
                definitions.commander_profiles.emplace(100 + i, rules::CommanderProfile{rank, 0, 0, {}, {}});
                rules::CombatTileSnapshot tile{};
                tile.unit = rules::CombatUnitSnapshot{};
                tile.unit->commander = rules::CommanderSnapshot{};
                tile.unit->commander->definition_id = 100 + i;
                tile.unit->commander->rank = 99 - rank; // Live rank is deliberately opposed.
                position.tiles.push_back(tile);
                position.countries.at(0).territory_order.push_back(i);
            }
            rules::CombatCountrySnapshot::CommanderRoster expected;
            for (int& id : expected) in >> id;
            require(bool(in) && rules::initial_country_commanders(position, definitions, 0) == expected,
                    "Initial roster differs from original stable first-eight selection");
            ++rosters;
        }
    }
    require(diplomacy == 64 && rosters == 8, "Original observation coverage incomplete");
    std::cout << "64 original diplomacy gates/RNG cursors and 8 original rosters match\n";
}

int main(int argc, char** argv) {
    try {
        require(argc >= 3, "diplomacy-test reference observations | fixtures assets career new-output");
        if (std::string(argv[1]) == "reference") { verify_reference(argv[2]); return 0; }
        require(std::string(argv[1]) == "fixtures" && argc == 5, "Unknown test mode");
        const fs::path assets = argv[2], output = argv[4];
        require(fs::create_directories(output), "Fixture output must be new");
        std::istringstream input(text(assets / "combat-catalog.txt"));
        const auto catalog = content::read_combat_catalog(input);
        const auto& defs = catalog.definitions;
        auto saved = persistence::decode_career_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                     text(assets / "profile-content-id.txt"), defs);
        require(saved.state.battle.has_value(), "Expected an actual existing battle");
        auto career = saved.state;
        const auto filename = career.battle_slot.substr(0, career.battle_slot.find(".btl") + 4);
        const auto initial = reference::read_battle_data(tools::read_file(assets / filename), reference::PayloadKind::scenario);
        const auto world = reference::read_world_map(tools::read_file(assets / (initial.header.map_id() == 1 ? "europe.bin" : "america.bin")));
        auto original_save = initial;
        original_save.kind = reference::PayloadKind::saved_game;
        // A saved cache may name generals no longer present in any territory.
        // Preserve its bytes rather than rerunning new-game selection.
        for (auto& country : original_save.countries) {
            auto& extra = country.saved_extension.emplace();
            for (int byte = 32; byte < 56; ++byte) extra[byte] = std::byte{255};
            for (int slot = 0; slot < 8; ++slot)
                for (int byte = 0; byte < 4; ++byte)
                    extra[slot * 4 + byte] = static_cast<std::byte>((std::uint32_t{9000} + slot) >> (8 * byte));
        }
        const auto imported = content::initialize_combat_snapshot(original_save, world, catalog);
        for (const auto& [id, country] : imported.countries) {
            (void)id;
            for (int slot = 0; slot < 8; ++slot)
                require(country.initial_commanders->at(slot) == 9000 + slot, "Original saved cache was recomputed from live generals");
        }
        require(runtime::restore_initial_battle_content(*career.battle, initial, world, catalog), "Legacy metadata was not absent");
        auto stripped = career;
        stripped.battle->item_shops = saved.state.battle->item_shops;
        for (auto& [id, country] : stripped.battle->position.countries) {
            country.initial_commanders = saved.state.battle->position.countries.at(id).initial_commanders;
            country.headquarters_deployment_capacity = saved.state.battle->position.countries.at(id).headquarters_deployment_capacity;
        }
        require(stripped == saved.state, "Metadata upgrade changed gameplay/HQ/RNG");
        require(!runtime::restore_initial_battle_content(*career.battle, initial, world, catalog), "Roster upgrade is not idempotent");
        // A mismatched identity must not partially populate any cache.
        auto wrong = saved.state; wrong.battle->position.countries.at(0).name = "wrong";
        const auto unchanged = wrong;
        bool rejected = false;
        try { runtime::restore_initial_battle_content(*wrong.battle, initial, world, catalog); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected && wrong == unchanged, "Mismatched initial scenario was not rejected atomically");
        const auto write = [&](const runtime::CareerState& state, const std::string& name) {
            const auto bytes = persistence::encode_career_save(state, 1, defs);
            std::ofstream file(output / (name + ".ew4save"), std::ios::binary);
            file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            require(bool(file), "Could not write fixture");
            require(persistence::decode_career_save(bytes, state.content_id, state.profile_content_id, defs).state == state,
                    "Career quote/roster roundtrip changed state");
            const auto battle = persistence::encode_game_save(*state.battle, 1, defs);
            require(persistence::decode_game_save(battle, state.content_id, defs).state == *state.battle,
                    "Standalone quote/roster roundtrip changed state");
        };
        write(career, "upgraded");
        auto& game = *career.battle;
        const int player = game.turn.current_country;
        int enemy = -1, source = -1, target = -1;
        for (const auto& [id, country] : game.position.countries)
            if (country.ai_controlled && country.initial_commanders->front() >= 0 && country.territory_order.size() > 2) {
                enemy = id; break;
            }
        for (int tile : game.position.countries.at(player).territory_order) {
            const auto& unit = game.position.tiles.at(tile).unit;
            if (!unit || (unit->commander && unit->commander->headquarters_owned) ||
                defs.armies.at(unit->definition_index).category != rules::ArmyCategory::infantry ||
                game.position.tiles.at(tile).terrain_id == 1) continue;
            for (int next : game.position.grid.neighbors(tile))
                if (next >= 0 && game.position.tiles.at(next).active && game.position.tiles.at(next).terrain_id != 1 &&
                    !game.position.tiles.at(next).unit) { source = tile; target = next; break; }
            if (target >= 0) break;
        }
        require(enemy >= 0 && target >= 0, "No isolated diplomacy boundary available");
        game.turn = {player}; game.ai = {}; game.battle.player_won.reset();
        game.battle.events.clear(); game.battle.game_mode = 2;
        career.campaign_result.reset(); career.conquest_result.reset();
        rules::change_territory_owner(game.position, target, enemy);
        auto& origin = game.position.tiles.at(source);
        auto& destination = game.position.tiles.at(target);
        origin.unit->commander.reset(); origin.unit->movement = 30;
        origin.unit->morale = 0; origin.unit->attack_blocked = false;
        destination.construction = rules::ConstructionSnapshot{0, 1};
        destination.capture_event = -1; destination.objective = 0;
        destination.terrain_id = origin.terrain_id; destination.movement_cost = 1;
        for (int kind = 0; kind < 4; ++kind) {
            auto before = career;
            auto& state = *before.battle;
            state.position.countries.at(enemy).relationship_group = kind < 2 ? state.position.countries.at(player).relationship_group : 4;
            state.position.countries.at(enemy).capture_warning_issued = kind == 1 || kind == 3;
            bool exercised = false;
            for (int seed = 1; seed <= 128; ++seed) {
                state.battle_random.seed(seed);
                auto after = before; auto& result_state = *after.battle;
                const auto result = rules::execute_movement(result_state.position, defs, player, source, target,
                    result_state.battle, result_state.battle_random, result_state.platform_random, false, &result_state.headquarters);
                require(result.status == rules::MovementStatus::applied, "Controlled diplomacy move rejected");
                if (result.diplomacy_notice != kind) continue;
                require(result.quotes.size() == 1 && result.quotes[0].kind == static_cast<rules::CommanderQuoteKind>(kind + 3),
                        "Real movement did not publish requested diplomacy");
                auto expected_random = state.platform_random;
                require(result.quotes[0].variant == expected_random.draw(4) + 1 &&
                        result_state.platform_random.state() == expected_random.state(), "Movement diplomacy did not consume exactly one shared draw");
                runtime::present_action_dialogue(result_state, defs, result);
                require(result_state.turn.quote == result.quotes[0], "Runtime did not preserve sampled diplomacy");
                const auto stem = "move-" + std::to_string(kind);
                write(before, stem + "-before"); write(after, stem + "-after");
                auto invalid = after; invalid.battle->turn.quote->variant = 5;
                bool refused = false;
                try { (void)persistence::encode_career_save(invalid, 1, defs); } catch (const persistence::SaveError&) { refused = true; }
                require(refused, "Diplomacy variant five was accepted");
                auto instant = before; auto& instant_state = *instant.battle;
                const auto instant_result = rules::execute_movement(instant_state.position, defs, player, source, target,
                    instant_state.battle, instant_state.battle_random, instant_state.platform_random, true, &instant_state.headquarters);
                require(instant_result.status == rules::MovementStatus::applied && instant_result.quotes.empty() &&
                        instant_state.platform_random.state() == state.platform_random.state(), "Instant diplomacy consumed presentation RNG");
                std::cout << stem << " source=" << source << " target=" << target << " speaker=" << result.quotes[0].commander
                          << " variant=" << result.quotes[0].variant << " key=" << runtime::commander_quote_text_key(result.quotes[0]) << '\n';
                exercised = true; break;
            }
            require(exercised, "No controlled seed reached a required diplomacy branch");
        }
        auto attack_before = career;
        auto& attack_game = *attack_before.battle;
        attack_game.position.countries.at(enemy).relationship_group = 4;
        attack_game.position.countries.at(enemy).capture_warning_issued = true;
        attack_game.position.tiles.at(target).unit = attack_game.position.tiles.at(source).unit;
        attack_game.position.tiles.at(target).unit->identity = rules::allocate_unit_identity(attack_game.position);
        auto attack_after = attack_before;
        auto& attacking = *attack_after.battle;
        const auto attack = rules::execute_attack(attacking.position, defs, {player, source, target, false},
            attacking.battle, attacking.headquarters, attacking.battle_random, attacking.platform_random);
        require(attack.status == rules::AttackStatus::applied && attack.diplomacy_quote.has_value(),
                "Actual attack did not sample diplomacy");
        auto silent = attack_before;
        auto& silent_game = *silent.battle;
        silent_game.position.countries.at(enemy).initial_commanders->fill(-1);
        const auto silent_attack = rules::execute_attack(silent_game.position, defs, {player, source, target, false},
            silent_game.battle, silent_game.headquarters, silent_game.battle_random, silent_game.platform_random);
        require(silent_attack.status == rules::AttackStatus::applied && !silent_attack.diplomacy_quote,
                "No-speaker attack unexpectedly sampled diplomacy");
        auto expected_random = silent_game.platform_random;
        require(attack.diplomacy_quote->variant == expected_random.draw(4) + 1 &&
                attacking.platform_random.state() == expected_random.state(), "Diplomacy did not follow attack award draws");
        silent_game.platform_random = attacking.platform_random;
        silent_game.position.countries.at(enemy).initial_commanders = attacking.position.countries.at(enemy).initial_commanders;
        require(silent == attack_after, "Diplomacy presentation changed other attack state");
        runtime::present_action_dialogue(attacking, defs, attack);
        require(attacking.turn.quote == attack.diplomacy_quote, "Attack diplomacy was not the final presentation consumer");
        write(attack_before, "attack-before"); write(attack_after, "attack-after");
        std::cout << "attack source=" << source << " target=" << target << " key="
                  << runtime::commander_quote_text_key(*attack.diplomacy_quote) << '\n';
        auto missing = attack_before;
        missing.battle->position.countries.at(enemy).initial_commanders.reset();
        const auto missing_before = missing;
        bool missing_rejected = false;
        try {
            auto& s = *missing.battle;
            (void)rules::execute_attack(s.position, defs, {player, source, target, false},
                s.battle, s.headquarters, s.battle_random, s.platform_random);
        } catch (const std::invalid_argument&) { missing_rejected = true; }
        require(missing_rejected && missing == missing_before, "Missing cache did not reject atomically");
        std::cout << "Legacy metadata-only upgrade, identity rejection, four actual movement branches, attack ordering, instant gates and both save codecs passed\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
