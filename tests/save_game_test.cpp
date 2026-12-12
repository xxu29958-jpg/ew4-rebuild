#include "content/combat_position.hpp"
#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/field_supply.hpp"
#include "rules/movement_action.hpp"
#include "rules/territory.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
using namespace ew4;
using namespace rules;
using namespace persistence;
namespace fs = std::filesystem;
constexpr const char *content_id = "ew4-test-content/v1";
void require(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F function, SaveErrorKind kind) {
    try {
        function();
    } catch (const SaveError &error) {
        require(error.kind == kind, error.what());
        return;
    }
    throw std::runtime_error("Expected save error was not raised");
}
CombatDefinitions definitions() {
    CombatDefinitions d;
    d.armies = {{0, ArmyCategory::infantry, 0, 10, 20, 0, 1, 1, 1000, 4, 0}};
    d.armies.push_back(d.armies[0]);
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.commanders[42] = {{-1, -1, -1, -1}};
    for (int id = 0; id < 47; ++id)
        d.cards[id] = {CardKind::special, -1, 0, 9999, 9999, 0};
    d.cards[46] = {CardKind::special, -1, 0, 40, 0, 0};
    return d;
}
runtime::GameState action_state() {
    runtime::GameState s;
    s.content_id = content_id;
    s.position.grid = {3, 1};
    s.position.tiles.resize(3);
    s.position.countries.emplace(0, CombatCountrySnapshot{1, true, 0});
    s.position.countries.emplace(1, CombatCountrySnapshot{2, false, 0});
    s.position.countries.at(0).territory_order = {0, 1};
    s.position.countries.at(1).territory_order = {2};
    s.position.countries.at(0).resources.money = 41;
    for (auto &[id, country] : s.position.countries) {
        (void)id;
        country.army_technology.fill(-1);
    }
    for (int i = 0; i < 3; ++i) {
        auto &tile = s.position.tiles[i];
        tile.active = true;
        tile.country = i == 2 ? 1 : 0;
        tile.movement_cost = 2;
        if (i != 1) {
            tile.unit = CombatUnitSnapshot{0, 1000, 1000, 0, 0, 0, {}};
            tile.unit->identity = allocate_unit_identity(s.position);
            tile.unit->movement = 4;
        }
    }
    s.battle = {1, 2, 20, 1, {}};
    s.turn.current_country = 0;
    s.ai.submitted = AiCommand{AiCommandKind::move, 0, -1, 0, 1, 0, false};
    s.ai.followup = AiFollowup{AiCommandKind::attack, -1, 1, 2, 1};
    s.bounds = {0, 0, 3, 1};
    s.battle_random.restore_state(0x7123456789abcdefull);
    s.platform_random = PlatformRandom(91);
    for (int i = 0; i < 17; ++i)
        (void)s.platform_random.next();
    return s;
}
runtime::GameState populated_state() {
    auto s = action_state();
    auto &tile = s.position.tiles[0];
    tile.terrain_id = 8;
    tile.vegetation = 2;
    tile.construction = ConstructionSnapshot{2, 3, 4, true, 3};
    tile.installation = 2;
    tile.fire = 3;
    tile.river_edges = 23;
    tile.sea_blocked_edges = 11;
    tile.bridge_edges = {1, 2, 4};
    tile.objective = 1;
    tile.capture_event = 7;
    auto &u = *tile.unit;
    u.definition_index = 1;
    u.strength = 773;
    u.maximum_strength = 1234;
    u.morale = -2;
    u.veteran_level = 2;
    u.fort_cooldown = 3;
    u.movement = 6;
    u.attack_blocked = true;
    u.damage_experience = 88;
    u.base_morale = -1;
    u.morale_duration = 5;
    u.morale_situation = 2;
    u.fire = 3;
    u.transported = true;
    u.recovery_requested = true;
    u.behavior = 2;
    u.pending_behavior = 3;
    u.behavior_round = 9;
    u.objective = 1;
    u.death_event = 6;
    u.facing_positive = false;
    u.attack_available_cached = true;
    u.commander = CommanderSnapshot{42, {1, 2, 3, 4, 5, 6, 7}, 3, {18, 19}, 4, 2, true, 5};
    auto &c = s.position.countries.at(0);
    c.defense_bonus = 0.125f;
    c.morale_pressure = 2;
    c.survival_mode = 1;
    c.local_player = true;
    c.capture_warning_issued = true;
    c.name = "France";
    c.last_command_instant = true;
    for (std::size_t i = 0; i < c.kills_by_type.size(); ++i)
        c.kills_by_type[i] = static_cast<int>(i + 1);
    c.resources = {123, 456, 789};
    c.income_multiplier = 0.75f;
    c.income_technology = {3, 2, 1};
    for (std::size_t i = 0; i < c.card_cooldowns.size(); ++i)
        c.card_cooldowns[i] = static_cast<int>(i + 2);
    c.turn_started = true;
    c.turn_flag78 = true;
    c.elimination_reported = true;
    c.army_country_name = "france";
    for (std::size_t i = 0; i < c.army_technology.size(); ++i)
        c.army_technology[i] = static_cast<int>(i % 3);
    c.transport_technology = 2;
    s.battle.game_mode = 2;
    s.battle.player_won = false;
    s.battle.collected_medals = 17;
    TriggerEventSnapshot e{7, 2, 5, 4, 19, 2, {}, true};
    e.country_name = {'F', 'r', 'a', 'n', 'c', 'e', 0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    s.battle.events.push_back(e);
    TavernSnapshot tavern;
    tavern.tile = 0;
    tavern.count = 2;
    for (int i = 0; i < 5; ++i)
        tavern.offers[i] = {42, i + 1, i + 2, i + 3, i + 4};
    s.battle.taverns.push_back(tavern);
    s.turn.prompt = TurnPrompt::dialogue;
    s.turn.dialogue = 19;
    s.headquarters = {82, 192};
    s.headquarters.commander_roster = {42};
    u.commander->rank_experience = 321;
    u.commander->nobility_experience = 87;
    s.ai.submitted = AiCommand{AiCommandKind::commander, 0, 7, 0, 1, 3, false};
    s.ai.followup = AiFollowup{AiCommandKind::card, 46, 1, 1, 2};
    return s;
}
void continue_turn(runtime::GameState &s, const CombatDefinitions &d) {
    const auto move = settle_ai_command(s.position, d, s.battle, s.turn, s.headquarters, s.ai, s.battle_random,
                                        s.platform_random);
    require(std::get<MovementResult>(move.action).status == MovementStatus::applied &&
                s.position.tiles[1].unit->identity == 1,
            "Restored move failed or changed identity");
    const auto tick = advance_ai_tick(s.position, d, s.battle, s.turn, s.headquarters, s.ai, s.bounds,
                                      s.battle_random, s.platform_random, false);
    require(tick.status == AiTickStatus::submitted && !tick.plan && s.ai.submitted->kind == AiCommandKind::attack,
            "Restored continuation did not submit remembered attack");
    const auto attack = settle_ai_command(s.position, d, s.battle, s.turn, s.headquarters, s.ai, s.battle_random,
                                          s.platform_random);
    require(std::get<AttackResult>(attack.action).status == AttackStatus::applied &&
                s.position.tiles[2].unit->strength < 1000,
            "Restored attack did not damage opponent");
    const auto end = advance_ai_tick(s.position, d, s.battle, s.turn, s.headquarters, s.ai, s.bounds,
                                     s.battle_random, s.platform_random, false);
    require(end.status == AiTickStatus::country_advanced && s.turn.current_country == 1,
            "Restored AI did not hand off to player");
}
void put32(std::vector<std::byte> &bytes, std::size_t offset, std::uint32_t word) {
    for (int i = 0; i < 4; ++i)
        bytes.at(offset + i) = static_cast<std::byte>((word >> (i * 8)) & 255);
}
void repair_crc(std::vector<std::byte> &bytes) {
    // Independent table-based oracle, unlike the production bitwise loop.
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        auto word = i;
        for (int j = 0; j < 8; ++j)
            word = (word & 1) ? (word >> 1) ^ 0xedb88320u : word >> 1;
        table[i] = word;
    }
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < bytes.size() - 4; ++i)
        crc = table[(crc ^ std::to_integer<unsigned>(bytes[i])) & 255] ^ (crc >> 8);
    put32(bytes, bytes.size() - 4, ~crc);
}
CombatDefinitions landing_definitions() {
    CombatDefinitions d;
    d.armies = {{0, ArmyCategory::infantry, 0, 10, 10, 0, 1, 1, 100, 3}};
    d.terrain_type_by_id[0] = 0;
    d.terrain_type_by_id[1] = 0;
    d.terrain_movement[0] = 1;
    d.terrain_penalties[0] = {0, 0, 0};
    d.installation_penalties[0] = {0, 0, 0};
    d.construction_avoid[0] = {0, 0};
    d.construction_supply[0] = {15, 24};
    d.construction_supply[3] = {15, 24};
    d.construction_income[3] = {{6, 1, 0}, {10, 2, 0}};
    return d;
}

// Mirrors tests/steady_battle_test.cpp sea-lane support fixture, with an
// embarked infantry unit so a legal sea-to-land movement can be executed.
runtime::GameState landing_state(int source, const CombatDefinitions& d) {
    runtime::GameState s;
    s.content_id = "review-natural-sea-supply-landing";
    auto& p = s.position;
    p.ruleset = BattleRuleset::steady;
    p.city_industry = true;
    p.grid = {13, 2};
    p.tiles.resize(26);
    p.player_sector = 0;
    p.geographic_sectors.assign(26, 0);
    p.countries.emplace(0, CombatCountrySnapshot{1, false, 0});
    p.countries.emplace(1, CombatCountrySnapshot{2, true, 0});
    for (auto& [id, country] : p.countries) {
        (void)id;
        country.survival_mode = 1;
        country.card_cooldowns.fill(-1);
    }
    for (int id = 0; id < 26; ++id) {
        auto& tile = p.tiles[id];
        tile.active = true;
        tile.terrain_id = id < 13 ? 1 : 0;
        tile.movement_cost = 1;
    }
    change_territory_owner(p, 0, 0);
    p.tiles[0].construction = ConstructionSnapshot{3, 2};
    change_territory_owner(p, source, 0);
    auto& u = p.tiles[source].unit.emplace(CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}});
    u.identity = allocate_unit_identity(p);
    u.command_sector = 0;
    u.transported = true;
    u.movement = 3;
    p.countries.at(0).resources = {50, 20, 30};
    p.countries.at(0).sector_budgets[0] = {50, 20, 0};
    s.turn.current_country = 0;
    s.battle = {2, 1, 30, 1};
    s.battle.command_centers = {0};
    s.bounds = {0, 0, 13, 2};
    settle_theater_support(p, d, 0);
    require(p.tiles[source].unit->supply_cost == source, "Natural sea cost differs from distance");
    return s;
}

void supply_landing() {
    const auto d = landing_definitions();
    for (bool instant : {false, true}) for (int cost : {8, 10}) for (bool landing : {false, true}) {
        auto s = landing_state(cost, d);
        auto old = encode_game_save(s, 1, d);
        put32(old, 8, 28);
        repair_crc(old);
        auto migrated = decode_game_save(old, s.content_id, d);
        require(migrated.state == s && migrated.format_version == 28, "Legacy sea settlement did not migrate");
        const int target = landing ? cost + 13 : cost - 1;
        auto move = [&](auto& path) {
            const auto r = execute_movement(path.position, d, 0, cost, target, path.battle,
                                            path.battle_random, path.platform_random, instant, &path.headquarters);
            require(r.status == MovementStatus::applied, "Supply test movement rejected");
            const auto& u = *path.position.tiles[target].unit;
            require(u.supply_cost == cost && u.extended_sea_supply == (cost > theater_land_supply_limit),
                    "Movement changed the prior settlement");
        };
        move(s);
        move(migrated.state);
        const auto bytes = encode_game_save(migrated.state, 2, d);
        auto cold = decode_game_save(bytes, s.content_id, d).state;
        require(cold == s && encode_game_save(cold, 2, d) == bytes, "Cold landing lost a settled fact");
        runtime::CareerState career{};
        career.content_id = s.content_id;
        career.profile_content_id = "profile/v1";
        career.battle = s;
        career.battle_slot = "world1805-theater.btl";
        auto nested = decode_career_save(encode_career_save(career, 2, d), s.content_id, career.profile_content_id, d);
        require(nested.state == career, "Career lost sea settlement on landing");
        for (int bad : {-2, 17}) {
            auto invalid = cold;
            invalid.position.tiles[target].unit->supply_cost = bad;
            rejects([&] { encode_game_save(invalid, 2, d); }, SaveErrorKind::invalid_state);
        }
        auto forged = cold;
        forged.position.tiles[target].unit->extended_sea_supply = cost <= theater_land_supply_limit;
        rejects([&] { encode_game_save(forged, 2, d); }, SaveErrorKind::invalid_state);
        if (cost > theater_land_supply_limit) {
            auto isolated = cold;
            isolated.position.tiles[target].unit->turns_isolated = 1;
            rejects([&] { encode_game_save(isolated, 2, d); }, SaveErrorKind::invalid_state);
        }
        for (auto* game : {&s, &cold, &*nested.state.battle}) {
            ++game->battle.round;
            settle_theater_support(game->position, d, 0);
        }
        require(cold == s && *nested.state.battle == s &&
                cold.battle_random.state() == s.battle_random.state() &&
                cold.platform_random.state() == s.platform_random.state() &&
                cold.strategy_random.state() == s.strategy_random.state(),
                "Resuming supply changed full state or random streams");
        const auto& settled = *cold.position.tiles[target].unit;
        require(settled.extended_sea_supply == (!landing && cost - 1 > theater_land_supply_limit) &&
                (landing ? settled.supply_cost <= theater_land_supply_limit : settled.supply_cost == cost - 1),
                "Next settlement failed to retire or refresh the sea range");
    }
}

void codec() {
    supply_landing();
    const auto d = definitions();
    auto source = populated_state();
    const auto bytes = encode_game_save(source, 7, d);
    const auto restored = decode_game_save(bytes, content_id, d);
    require(restored.generation == 7 && restored.state == source, "Roundtrip lost modeled state fields");
    require(encode_game_save(restored.state, 7, d) == bytes, "Save is not byte-stable");
    require(!restored.viewport, "Unspecified view was invented");
    const BattleViewport viewport{1100.25f, -32.5f, .75f};
    const auto viewed_bytes = encode_game_save(source, 7, d, viewport);
    const auto viewed = decode_game_save(viewed_bytes, content_id, d);
    require(viewed.state == source && viewed.viewport == viewport,
            "Saved view changed battle facts or lost coordinates");
    // Literal little-endian trailer independently specifies present/x/y/scale.
    const unsigned char expected_view[] = {1, 0, 136, 137, 68, 0, 0, 2, 194, 0, 0, 64, 63};
    for (std::size_t i = 0; i < sizeof(expected_view); ++i)
        require(std::to_integer<unsigned>(viewed_bytes[viewed_bytes.size() - 17 + i]) == expected_view[i],
                "Viewport wire representation differs from literal oracle");
    // Frozen by the previous codec from this synthetic state, before reaction flags existed.
    const auto old_bytes = tools::read_file(fs::path(__FILE__).parent_path() / "fixtures/populated-v8.ew4fixture");
    const auto old_view = decode_game_save(old_bytes, content_id, d);
    auto upgraded = source;
    upgraded.position.ruleset = BattleRuleset::steady;
    require(old_view.state == upgraded && !old_view.viewport && old_view.format_version == 8,
            "Old battle acquired a fabricated view or lost game state");
    upgraded.ai.submitted = AiCommand{AiCommandKind::steady_attack, 0, -1, 0, 2};
    require(decode_game_save(encode_game_save(upgraded, 8, d), content_id, d).state == upgraded,
            "Reopening the battle restored a reaction or allowed rest after attacking");
    for (float invalid : {0.f, -1.f, std::numeric_limits<float>::infinity(),
                           std::numeric_limits<float>::quiet_NaN()}) {
        rejects([&] { encode_game_save(source, 7, d, BattleViewport{1, 2, invalid}); },
                SaveErrorKind::invalid_state);
    }
    auto invalid_view = viewed_bytes;
    put32(invalid_view, invalid_view.size() - 8, 0); // Zero scale, valid checksum.
    repair_crc(invalid_view);
    rejects([&] { decode_game_save(invalid_view, content_id, d); }, SaveErrorKind::corrupt);
    auto oracle = bytes;
    repair_crc(oracle);
    require(oracle == bytes, "CRC oracle differs");
    for (std::size_t length = 0; length < bytes.size(); ++length)
        rejects([&] { decode_game_save(std::span(bytes).first(length), content_id, d); }, SaveErrorKind::corrupt);
    for (std::size_t i = 12; i < bytes.size(); ++i) {
        auto bad = bytes;
        bad[i] ^= std::byte{1};
        rejects([&] { decode_game_save(bad, content_id, d); }, SaveErrorKind::corrupt);
    }
    auto bad = bytes;
    put32(bad, 8, 0xffffffffu);
    rejects([&] { decode_game_save(bad, content_id, d); }, SaveErrorKind::incompatible);
    rejects([&] { decode_game_save(bytes, "other-content", d); }, SaveErrorKind::incompatible);
    bad = bytes;
    put32(bad, bad.size() - 8, 31);
    repair_crc(bad);
    rejects([&] { decode_game_save(bad, content_id, d); }, SaveErrorKind::corrupt);
    bad = bytes;
    put32(bad, 24 + source.content_id.size() + 8, 1000001);
    repair_crc(bad);
    rejects([&] { decode_game_save(bad, content_id, d); }, SaveErrorKind::corrupt);
    source.position.tiles[2].unit->identity = 1;
    rejects([&] { encode_game_save(source, 1, d); }, SaveErrorKind::invalid_state);
    auto live = action_state();
    auto resumed = decode_game_save(encode_game_save(live, 1, d), content_id, d).state;
    continue_turn(live, d);
    continue_turn(resumed, d);
    require(live == resumed, "Save/resume changed continuous AI result or random stream");
    auto prompt = action_state();
    prompt.turn = {0, TurnPrompt::dialogue, 19};
    require(decode_game_save(encode_game_save(prompt, 1, d), content_id, d).state == prompt,
            "Dialogue resume lost prompt");
    std::cout << "All modeled fields, CRC oracle, every truncation/byte mutation, invalid state and deterministic "
                 "AI continuation passed\n";
}
void write_bytes(const fs::path &path, const std::vector<std::byte> &bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    require(!out.fail(), "Fixture write failed");
}
void store_tests(const fs::path &base) {
    const auto d = definitions();
    const auto root =
        base / ("test-" + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    require(fs::create_directories(root), "Store test requires new owned directory");
    require(!load_game(root, content_id, d).saved, "New store is not empty");
    auto s = action_state();
    require(save_game(root, s, d, 0) == 1, "First generation");
    const auto first = tools::read_file(root / "slot-a.ew4save");
    s.position.countries.at(0).resources.money = 48;
    require(save_game(root, s, d, 1) == 2, "Second generation");
    require(tools::read_file(root / "slot-a.ew4save") == first, "New save overwrote last valid generation");
    auto loaded = load_game(root, content_id, d);
    require(loaded.saved->generation == 2 && loaded.saved->state == s && !loaded.recovered_from_corruption,
            "Newest snapshot not selected");
    rejects([&] { save_game(root, s, d, 1); }, SaveErrorKind::conflict);
    bool lock_rejected = false;
    require(save_game(root, s, d, 2,
                      [&](SaveStage stage) {
                          if (stage == SaveStage::pending_written) {
                              rejects([&] { save_game(root, s, d, 2); }, SaveErrorKind::busy);
                              lock_rejected = true;
                          }
                      }) == 3 &&
                lock_rejected,
            "Concurrent writer did not reject");
    auto damaged = tools::read_file(root / "slot-a.ew4save");
    damaged.back() ^= std::byte{1};
    write_bytes(root / "slot-a.ew4save", damaged);
    loaded = load_game(root, content_id, d);
    require(loaded.saved->generation == 2 && loaded.saved->state == s && loaded.recovered_from_corruption &&
                !loaded.diagnostics.empty(),
            "Corruption recovery was not explicit or selected wrong generation");
    require(save_game(root, loaded.saved->state, d, 2) == 3, "Recovered save could not continue");
    auto future = tools::read_file(root / "slot-a.ew4save");
    put32(future, 8, 0xffffffffu);
    write_bytes(root / "slot-a.ew4save", future);
    rejects([&] { load_game(root, content_id, d); }, SaveErrorKind::incompatible);
    rejects([&] { save_game(root, s, d, 2); }, SaveErrorKind::incompatible);
    require(tools::read_file(root / "slot-a.ew4save") == future, "Unsupported save was overwritten");
    const auto failure = root / "write-failure";
    fs::create_directory(failure);
    require(save_game(failure, s, d, 0) == 1, "Failure fixture initialization");
    fs::create_directory(failure / "slot.pending");
    rejects([&] { save_game(failure, s, d, 1); }, SaveErrorKind::io);
    require(load_game(failure, content_id, d).saved->state == s, "Failed write damaged prior save");
    const auto uncertain = root / "uncertain";
    fs::create_directory(uncertain);
    rejects(
        [&] {
            save_game(uncertain, s, d, 0, [](SaveStage stage) {
                if (stage == SaveStage::committed)
                    throw std::runtime_error("Lost completion acknowledgement");
            });
        },
        SaveErrorKind::commit_uncertain);
    require(load_game(uncertain, content_id, d).saved->generation == 1,
            "Uncertain commit did not resolve on reload");
    const auto unreadable = root / "all-unreadable";
    fs::create_directory(unreadable);
    auto broken = first;
    broken.back() ^= std::byte{1};
    for (const char *name : {"slot-a.ew4save", "slot-b.ew4save"}) {
        write_bytes(unreadable / name, broken);
        rejects([&] { load_game(unreadable, content_id, d); }, SaveErrorKind::corrupt);
        rejects([&] { save_game(unreadable, s, d, 0); }, SaveErrorKind::corrupt);
        require(tools::read_file(unreadable / name) == broken,
                "New-game write replaced unreadable progress");
        require(!fs::exists(unreadable / "slot.pending"), "Rejected write created pending state");
    }
    std::cout << "Two generations, corruption recovery, stale/concurrent writers, future versions, write failure "
                 "and uncertain commit passed\n";
}
void real_map(const char *cat, const char *map, const char *original) {
    std::ifstream input(cat);
    const auto catalog = content::read_combat_catalog(input);
    const auto world = reference::read_world_map(tools::read_file(map));
    const auto saved = reference::read_saved_battle(tools::read_file(original));
    runtime::GameState s;
    s.content_id = "frozen-map-test/v1";
    s.position = content::initialize_combat_snapshot(saved.battle, world, catalog);
    s.battle = content::initialize_battle_rules(saved.battle, 1, 8);
    s.turn = content::initialize_battle_turn_cursor(saved);
    s.bounds = {0, 0, world.width, world.height};
    const auto bytes = encode_game_save(s, 1, catalog.definitions);
    require(decode_game_save(bytes, s.content_id, catalog.definitions).state == s,
            "Independent restore changed initialized original-map fields");
    auto uninterrupted = s;
    const auto first = execute_movement(uninterrupted.position, catalog.definitions, 0, 2786, 2943,
                                        uninterrupted.battle, uninterrupted.battle_random, uninterrupted.platform_random, false);
    require(first.status == MovementStatus::applied, "Frozen map first move failed");
    auto resumed = decode_game_save(encode_game_save(uninterrupted, 2, catalog.definitions), s.content_id,
                                    catalog.definitions)
                       .state;
    for (auto *state : {&uninterrupted, &resumed}) {
        const auto next = execute_movement(state->position, catalog.definitions, 0, 2953, 2955, state->battle,
                                           state->battle_random, state->platform_random, false);
        require(next.status == MovementStatus::applied, "Frozen map second move failed");
    }
    require(resumed == uninterrupted, "Checkpoint between real-map moves changed units, territory, events or RNG");
    std::cout << "Original-map initialized state preserved: " << s.position.tiles.size() << " tiles, "
              << s.position.countries.size() << " countries, " << bytes.size() << " save bytes\n";
}

// Write actual wire bytes for the independent Python outcome reader, including
// a landing before support is settled again. No telemetry accompanies the saves.
void evaluator_fixtures(const fs::path& root) {
    require(fs::create_directories(root), "Evaluator fixture needs a fresh directory");
    const auto d = landing_definitions();
    auto game = landing_state(10, d);
    const auto emit = [&](const char* name) {
        const auto bytes = encode_game_save(game, 1, d);
        require(decode_game_save(bytes, game.content_id, d).state == game, "Fixture failed round trip");
        write_bytes(root / name, bytes);
    };
    emit("sea");
    const auto movement = execute_movement(game.position, d, 0, 10, 23, game.battle,
                                           game.battle_random, game.platform_random, true, &game.headquarters);
    require(movement.status == MovementStatus::applied, "Evaluator landing rejected");
    game.battle.player_won = true;
    emit("landed");
    auto& unit = *game.position.tiles[23].unit;
    unit.supply_cost = theater_land_supply_limit;
    unit.extended_sea_supply = false;
    emit("win");
    game.position.countries.at(0).ai_controlled = true;
    game.position.countries.at(1).ai_controlled = false;
    game.battle.player_won = false;
    emit("loss");
    unit.supply_cost = theater_sea_supply_limit;
    unit.extended_sea_supply = true;
    emit("landed-loss");
}
} // namespace

int main(int argc, char **argv) {
    try {
        const auto d = definitions();
        if (argc == 1)
            codec();
        else if (argc == 3 && std::string(argv[1]) == "--evaluator")
            evaluator_fixtures(argv[2]);
        else if (argc == 3 && std::string(argv[1]) == "--store")
            store_tests(argv[2]);
        else if (argc == 3 && std::string(argv[1]) == "--write") {
            require(fs::create_directories(argv[2]), "Process fixture needs fresh directory");
            require(save_game(argv[2], action_state(), d, 0) == 1, "Initial process save failed");
            std::cout << "Fresh process wrote queued move and attack continuation, generation 1\n";
        } else if (argc == 3 && std::string(argv[1]) == "--resume") {
            auto saved = load_game(argv[2], content_id, d);
            require(saved.saved && saved.saved->generation == 1, "Expected generation 1 to resume");
            const auto original_bytes = tools::read_file(fs::path(argv[2]) / "slot-a.ew4save");
            const bool migrating = saved.saved->format_version == 1;
            auto expected = action_state();
            continue_turn(expected, d);
            continue_turn(saved.saved->state, d);
            require(saved.saved->state == expected, "New process differs from uninterrupted execution");
            require(save_game(argv[2], saved.saved->state, d, 1) == 2, "Continued state did not persist");
            if(migrating) require(tools::read_file(fs::path(argv[2]) / "format-v1-generation-1.ew4save")==original_bytes,
                                  "Format migration did not preserve exact old bytes");
            std::cout << "New process resumed move/attack, matched both RNG streams, handed off to human and "
                         "saved generation 2\n";
        } else if (argc == 4 && std::string(argv[1]) == "--interrupt") {
            auto loaded = load_game(argv[2], content_id, d);
            auto s = loaded.saved ? loaded.saved->state : action_state();
            s.position.countries.at(0).resources.money += 7;
            save_game(argv[2], s, d, loaded.saved ? loaded.saved->generation : 0, [&](SaveStage stage) {
                if (static_cast<int>(stage) == std::stoi(argv[3]))
                    std::_Exit(73);
            });
            throw std::runtime_error("Process interruption stage was not reached");
        } else if (argc == 7 && std::string(argv[1]) == "--check") {
            auto loaded = load_game(argv[2], content_id, d);
            const auto generation = static_cast<std::uint64_t>(std::stoull(argv[3]));
            require((loaded.saved ? loaded.saved->generation : 0) == generation,
                    "Wrong committed generation after interruption");
            if (loaded.saved)
                require(loaded.saved->state.position.countries.at(0).resources.money == std::stoi(argv[4]),
                        "Wrong committed funds after interruption");
            require(loaded.recovered_from_corruption == (std::stoi(argv[5]) != 0), "Wrong corruption status");
            require(loaded.interrupted_write_present == (std::stoi(argv[6]) != 0), "Wrong pending-write status");
            std::cout << "Committed generation " << generation << " and interruption/recovery status verified\n";
        } else if (argc == 5 && std::string(argv[1]) == "--map")
            real_map(argv[2], argv[3], argv[4]);
        else
            throw std::runtime_error("Unknown save test arguments");
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
