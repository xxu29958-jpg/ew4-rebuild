#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "persistence/battle_slots.hpp"
#include "runtime/new_game.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/tile_damage.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, persistence::SaveErrorKind kind) {
    try {
        f();
    } catch (const persistence::SaveError &e) {
        check(e.kind == kind, e.what());
        return;
    }
    throw std::runtime_error("Expected save failure missing");
}
rules::CombatDefinitions definitions() {
    rules::CombatDefinitions d;
    d.armies = {{0, rules::ArmyCategory::infantry, 0, 40, 40, 0, 1, 1, 100, 6, 0}};
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    for (int id = 1; id <= 5; ++id) {
        d.commanders[id] = {{-1, -1, -1, -1}};
        d.commander_profiles[id] = {0, 0, 0, {}, {-1, -1}};
    }
    return d;
}
runtime::GameState battle() {
    runtime::GameState s;
    s.content_id = "battle-test";
    s.position.grid = {2, 1};
    s.position.tiles.resize(2);
    s.position.countries[0] = {0, false, 0};
    s.position.countries[1] = {1, true, 0};
    for (int i = 0; i < 2; ++i) {
        auto &tile = s.position.tiles[i];
        tile.active = true;
        tile.country = i;
        s.position.countries[i].territory_order = {i};
        tile.unit = rules::CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
        tile.unit->identity = rules::allocate_unit_identity(s.position);
        tile.unit->movement = 6;
    }
    s.battle = {1, 1, 100, 0, {}};
    s.turn.current_country = 0;
    s.bounds = {0, 0, 2, 1};
    s.battle_random.seed(123);
    s.platform_random = rules::PlatformRandom(92);
    return s;
}
void embedded(const fs::path &root) {
    using namespace persistence;
    const auto d = definitions();
    std::istringstream input("EW4-RECRUITMENT 1 5\n1 245\n2 255\n3 300\n4 325\n5 350\n");
    const auto catalog = runtime::read_recruitment_catalog(input);
    auto c = runtime::new_career("battle-test", "profile-test");
    check(c.idle_headquarters.medals == 350 && c.badges == 1 && c.unlocked_commander_slots == 4,
          "Fresh original balances");
    check(runtime::recruit_commander(c, d, catalog, 1) && c.idle_headquarters.medals == 105, "Recruitment debit");
    const auto recruited = c;
    for (int id : {1, 2, 99})
        check(!runtime::recruit_commander(c, d, catalog, id) && c == recruited,
              "Rejected recruitment mutated profile");
    check(decode_career_save(encode_career_save(c, 1, d), c.content_id, c.profile_content_id, d).state == c,
          "Idle profile roundtrip");
    auto full = c;
    full.idle_headquarters.medals = 2000;
    for (int id : {2, 3, 4})
        check(runtime::recruit_commander(full, d, catalog, id), "Fill commander slots");
    const auto before = full;
    check(!runtime::recruit_commander(full, d, catalog, 5) && full == before, "Locked fifth slot charged");
    runtime::start_career_battle(c, battle(), "first");
    check(c.idle_headquarters == rules::HeadquartersState{} && c.battle->headquarters.medals == 105,
          "Two profile authorities");
    check(!runtime::deploy_commander(c, d, 1, 1), "Enemy deployment accepted");
    c.battle->turn.prompt = rules::TurnPrompt::round_notice;
    check(!runtime::deploy_commander(c, d, 0, 1), "Deployment during prompt accepted");
    c.battle->turn.prompt = rules::TurnPrompt::none;
    check(runtime::deploy_commander(c, d, 0, 1), "Own deployment refused");
    check(!runtime::deploy_commander(c, d, 0, 1), "Duplicate deployment accepted");
    auto &commander = *c.battle->position.tiles[0].unit->commander;
    commander.rank_experience = 134;
    commander.nobility_experience = 1;
    c.battle->headquarters.medals += 3;
    const auto archived = *c.battle;
    auto bytes = encode_career_save(c, 1, d);
    check(decode_career_save(bytes, c.content_id, c.profile_content_id, d).state == c,
          "Active profile exact state/RNG roundtrip");
    rejects([&] { decode_career_save(bytes, c.content_id, "changed", d); }, SaveErrorKind::incompatible);
    bytes.back() ^= std::byte{1};
    rejects([&] { decode_career_save(bytes, c.content_id, c.profile_content_id, d); }, SaveErrorKind::corrupt);
    auto invalid = c;
    invalid.idle_headquarters.medals = 1;
    rejects([&] { encode_career_save(invalid, 1, d); }, SaveErrorKind::invalid_state);
    fs::create_directories(root);
    const auto generation = save_career(root, c, d, 0);
    auto next = c;
    runtime::start_career_battle(next, battle(), "second");
    check(next.battle->headquarters.medals == 108 &&
              next.battle->headquarters.reserve_commanders.at(1).rank_experience == 134 &&
              next.battle->headquarters.reserve_commanders.at(1).nobility_experience == 1,
          "Changing battle lost current growth/balance");
    check(*c.battle == archived, "Transition changed outgoing battle");
    for (auto stage : {SaveStage::pending_written, SaveStage::pending_flushed}) {
        try {
            save_career(root, next, d, generation, [&](SaveStage actual) {
                if (actual == stage)
                    throw std::runtime_error("injected interruption");
            });
            throw std::logic_error("Interruption injection did not run");
        } catch (const std::logic_error &) {
            throw;
        } catch (const std::runtime_error &) {
        }
        const auto recovered = load_career(root, c.content_id, c.profile_content_id, d);
        check(recovered.saved && recovered.saved->state == c && recovered.interrupted_write_present,
              "Interrupted profile transition exposed partial state");
    }
    check(save_career(root, next, d, generation) == 2, "Profile transition commit");
    rejects([&] { save_career(root, c, d, generation); }, SaveErrorKind::conflict);
    auto loaded = load_career(root, c.content_id, c.profile_content_id, d);
    check(loaded.saved->state == next, "Persisted next battle lost HQ");
    {
        std::ofstream corrupt(root / "slot-b.ew4save", std::ios::binary | std::ios::trunc);
        corrupt << "torn";
    }
    loaded = load_career(root, c.content_id, c.profile_content_id, d);
    check(loaded.recovered_from_corruption && loaded.saved->state == c,
          "Profile corruption did not recover whole prior snapshot");
    {
        std::ofstream corrupt(root / "slot-a.ew4save", std::ios::binary | std::ios::trunc);
        corrupt << "second torn record";
    }
    const auto broken_a = tools::read_file(root / "slot-a.ew4save");
    const auto broken_b = tools::read_file(root / "slot-b.ew4save");
    rejects([&] { load_career(root, c.content_id, c.profile_content_id, d); }, SaveErrorKind::corrupt);
    rejects([&] { save_career(root, c, d, 0); }, SaveErrorKind::corrupt);
    check(tools::read_file(root / "slot-a.ew4save") == broken_a &&
              tools::read_file(root / "slot-b.ew4save") == broken_b,
          "Fresh career replaced unreadable records");
    std::cout << "Career recruitment/deployment/transition, exact restore, interrupted writes, stale generation "
                 "and corruption recovery passed\n";
}
void real_content(const fs::path &assets) {
    std::ifstream catalog_input(assets / "combat-catalog.txt");
    auto catalog = content::read_combat_catalog(catalog_input);
    std::ifstream offers_input(assets / "recruitment.txt");
    auto offers = runtime::read_recruitment_catalog(offers_input);
    check(offers.medal_prices.at(118) == 595 && offers.medal_prices.at(183) == 365 &&
              !offers.medal_prices.contains(8),
          "Original medal offer data mismatch");
    auto career = runtime::new_career("real-content-test", "profile-test");
    check(runtime::recruit_commander(career, catalog.definitions, offers, 195),
          "Affordable original record refused");
    auto make = [&](const char *file, int mode, int player) {
        auto data = reference::read_battle_data(tools::read_file(assets / file), reference::PayloadKind::scenario);
        auto world = reference::read_world_map(
            tools::read_file(assets / (data.header.map_id() == 1 ? "europe.bin" : "america.bin")));
        return runtime::new_game(data, world, catalog, career.content_id, mode, player, 819);
    };
    runtime::start_career_battle(career, make("campaign1_01.btl", 1, -1), "toulon");
    auto &s = *career.battle;
    while (s.turn.prompt != rules::TurnPrompt::none)
        rules::acknowledge_turn_prompt(s.position, catalog.definitions, s.battle, s.turn, s.battle_random);
    int deployed = -1;
    for (std::size_t i = 0; i < s.position.tiles.size(); ++i)
        if (runtime::deploy_commander(career, catalog.definitions, static_cast<int>(i), 195)) {
            deployed = static_cast<int>(i);
            break;
        }
    check(deployed >= 0, "No playable Toulon HQ deployment");
    const auto original = career;
    auto encoded = persistence::encode_career_save(career, 1, catalog.definitions);
    check(
        persistence::decode_career_save(encoded, career.content_id, career.profile_content_id, catalog.definitions)
                .state == career,
        "Real battle career roundtrip");
    runtime::start_career_battle(career, make("conquest1.btl", 2, 0), "conquest");
    check(career.battle->headquarters.medals == 105 &&
              career.battle->headquarters.reserve_commanders.at(195) ==
                  *original.battle->position.tiles[deployed].unit->commander,
          "Campaign to conquest ownership transfer");
    std::cout << "Real content: recruit Caradja 245, deploy Toulon tile " << deployed
              << ", restore exact state, carry into conquest passed\n";
}
void manual_slots(const fs::path &root) {
    using namespace persistence;
    const auto d = definitions();
    runtime::RecruitmentCatalog offers{{{1, 100}, {2, 100}, {3, 100}}};
    auto current = runtime::new_career("battle-test", "profile-test");
    current.idle_headquarters.medals = 10000;
    check(runtime::recruit_commander(current, d, offers, 1), "First commander");
    check(runtime::recruit_commander(current, d, offers, 2), "Second commander");
    runtime::start_career_battle(current, battle(), "campaign1_01.btl-manual-test");
    check(runtime::deploy_commander(current, d, 0, 1), "Saved deployment");
    current.battle->position.tiles[0].unit->strength = 50;
    const auto saved = current;
    for (int i = 1; i <= 6; ++i)
        check(save_battle_slot(root, i, saved, d, 0) == 1, "Six independent manual slots");
    check(!load_battle_slot(root, 2, 1, current.content_id, current.profile_content_id, d).saved,
          "Campaign leaked into conquest");
    check(!fs::exists(root / "conquest"), "Read of empty mode created files");
    current.badges = 5;
    current.unlocked_commander_slots = 7;
    check(runtime::recruit_commander(current, d, offers, 3), "Later recruitment");
    current.battle->headquarters.medals = 9005;
    current.battle->position.tiles[0].unit->strength = 17;
    current.battle->position.tiles[0].unit->commander->rank_experience = 131;
    current.battle->battle_random.seed(77);
    current.battle->platform_random = rules::PlatformRandom(431);
    const auto before = current;
    const auto restored = runtime::restore_career_battle(current, saved);
    check(current == before, "Preparing a load mutated current state");
    check(restored.badges == 5 && restored.unlocked_commander_slots == 7 &&
          restored.battle->headquarters.medals == 9005 &&
          restored.battle->headquarters.commander_roster == current.battle->headquarters.commander_roster &&
          restored.battle->headquarters.reserve_commanders == current.battle->headquarters.reserve_commanders,
          "Old slot rolled back global headquarters");
    check(restored.battle->position.tiles[0].unit->strength == 50 &&
          restored.battle->position.tiles[0].unit->commander == current.battle->position.tiles[0].unit->commander &&
          restored.battle->battle_random.state() == 77 &&
          restored.battle->platform_random.state() == current.battle->platform_random.state(),
          "Battle was not restored with current commander and RNG");
    check(runtime::regroup_commander(current, d, 2, 1), "Consume deployed donor");
    const auto after_regroup = runtime::restore_career_battle(current, saved);
    check(!after_regroup.battle->position.tiles[0].unit->commander &&
          after_regroup.battle->headquarters.reserve_commanders == current.battle->headquarters.reserve_commanders &&
          after_regroup.battle->headquarters.commander_roster == current.battle->headquarters.commander_roster,
          "Loading resurrected consumed donor or lost regroup growth");
    check(load_battle_slot(root, 1, 1, current.content_id, current.profile_content_id, d).saved->state == saved,
          "Source manual snapshot was mutated by load");
    auto other = battle(); other.battle.game_mode = 2;
    const auto outgoing = current;
    preserve_suspended_battle(root, current, 2, d);
    runtime::start_career_battle(current, std::move(other), "conquest1.btl-manual-test");
    check(save_battle_slot(root, 1, current, d, 0) == 1, "Separate conquest slot");
    const auto suspended = load_battle_slot(root, 1, 0, current.content_id, current.profile_content_id, d);
    check(suspended.saved && suspended.saved->state == outgoing,
          "Suspended campaign lost its current turn or bank snapshot");
    const auto target = battle_slot_path(root, 2, 1);
    fs::create_directory(target / "slot.pending");
    rejects([&] { save_battle_slot(root, 1, current, d, 1); }, SaveErrorKind::io);
    check(load_battle_slot(root, 2, 1, current.content_id, current.profile_content_id, d).saved->state == current,
          "Failed overwrite lost prior slot");
    check(fs::remove(target / "slot.pending"), "Remove injected empty failure directory");
    check(save_battle_slot(root, 1, current, d, 1) == 2, "Overwrite retry");
    rejects([&] { save_battle_slot(root, 1, current, d, 1); }, SaveErrorKind::conflict);
    for (int index : {-1, 7})
        rejects([&] { battle_slot_path(root, 1, index); }, SaveErrorKind::invalid_state);
    auto corrupt = battle_slot_path(root, 1, 6) / "slot-a.ew4save";
    { std::ofstream stream(corrupt, std::ios::binary | std::ios::trunc); stream << "broken"; }
    rejects([&] { load_battle_slot(root, 1, 6, current.content_id, current.profile_content_id, d); }, SaveErrorKind::corrupt);
    auto campaign = saved;
    rejects([&] { save_battle_slot(root, 6, campaign, d, 0); }, SaveErrorKind::corrupt);
    std::cout << "Manual slots: current HQ/RNG retained, donor not resurrected, six slots and modes isolated, "
                 "suspended auto saved, failed overwrite/retry/stale token/corruption protected\n";
}
void deployment_boundaries() {
    auto data = definitions();
    for (int id : {6, 7}) {
        data.commanders[id] = data.commanders.at(1);
        data.commander_profiles[id] = data.commander_profiles.at(1);
    }
    auto state = battle();
    state.position.grid = {8, 1};
    state.position.tiles.resize(8);
    state.position.countries.at(0).territory_order.clear();
    state.position.countries.at(1).territory_order = {7};
    for (int index = 0; index < 8; ++index) {
        auto &tile = state.position.tiles[index];
        tile.active = true;
        tile.country = index == 7 ? 1 : 0;
        tile.unit = rules::CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
        tile.unit->identity = rules::allocate_unit_identity(state.position);
        tile.unit->movement = 6;
        if (index < 7) state.position.countries.at(0).territory_order.push_back(index);
    }
    state.bounds = {0, 0, 8, 1};
    auto career = runtime::new_career("battle-test", "profile-test");
    career.unlocked_commander_slots = 7;
    for (int id = 1; id <= 7; ++id) {
        career.idle_headquarters.commander_roster.push_back(id);
        career.idle_headquarters.reserve_commanders.emplace(id, rules::make_headquarters_commander(data, id));
    }
    runtime::start_career_battle(career, std::move(state), "deployment-test");
    for (int capacity : {-1, 0, 1, 2, 3, 4, 5, 6}) {
        auto limited = career;
        limited.battle->position.countries.at(0).headquarters_deployment_capacity = capacity;
        for (int id = 1; id <= 7; ++id) {
            const auto before = limited;
            const bool allowed = id <= capacity;
            check(runtime::can_deploy_commander(limited, id - 1, id) == allowed &&
                      runtime::deploy_commander(limited, data, id - 1, id) == allowed,
                  "Country-specific deployment capacity differs from the original boundary");
            if (!allowed) check(limited == before, "Refused capacity changed career state");
        }
        const auto encoded = persistence::encode_career_save(limited, 1, data);
        check(persistence::decode_career_save(encoded, limited.content_id, limited.profile_content_id, data).state == limited,
              "Country-specific deployment capacity did not survive a full career roundtrip");
    }
    {
        auto missing_capacity = career;
        missing_capacity.battle->position.countries.at(0).headquarters_deployment_capacity.reset();
        const auto unchanged = missing_capacity;
        check(!runtime::can_deploy_commander(missing_capacity, 0, 1) &&
                  !runtime::deploy_commander(missing_capacity, data, 0, 1) && missing_capacity == unchanged,
              "Known history accepted a deployment before restoring its scenario capacity");
        auto invalid_capacity = career;
        invalid_capacity.battle->position.countries.at(0).headquarters_deployment_capacity = 7;
        rejects([&] { persistence::encode_career_save(invalid_capacity, 1, data); },
                persistence::SaveErrorKind::invalid_state);
    }
    {
        // D016 preserves the old battle's eligibility when its history is unknown.
        auto legacy = career;
        auto& country = legacy.battle->position.countries.at(0);
        country.headquarters_deployments.reset();
        country.headquarters_deployment_capacity = 0;
        auto legacy_death = legacy;
        for (int id = 1; id <= 7; ++id)
            check(runtime::deploy_commander(legacy, data, id - 1, id),
                  "Unknown-history old battle unexpectedly acquired the new deployment cap");
        const auto encoded = persistence::encode_career_save(legacy, 1, data);
        const auto restored_legacy = persistence::decode_career_save(
            encoded, legacy.content_id, legacy.profile_content_id, data);
        check(restored_legacy.state == legacy && !country.headquarters_deployments,
              "Old battle roundtrip invented a deployment history or changed its state");
        check(runtime::deploy_commander(legacy_death, data, 0, 1), "Legacy first deployment refused");
        auto& active_legacy = *legacy_death.battle;
        const auto death = rules::apply_tile_damage(active_legacy.position, data, {0, 10000, 1},
            active_legacy.battle, active_legacy.battle_random, active_legacy.platform_random,
            &active_legacy.headquarters);
        check(death.died && runtime::deploy_commander(legacy_death, data, 1, 1) &&
                  !active_legacy.position.countries.at(0).headquarters_deployments,
              "D016 old battle no longer permits its existing post-death redeployment");
        runtime::start_career_battle(legacy, battle(), "after-legacy-battle");
        check(legacy.battle->position.countries.at(0).headquarters_deployments->empty() &&
                  runtime::deploy_commander(legacy, data, 0, 1) &&
                  legacy.battle->position.countries.at(0).headquarters_deployments == std::vector<std::int32_t>{1},
              "New battle after a legacy battle did not begin tracking headquarters deployments");
    }
    check(runtime::deploy_commander(career, data, 0, 1), "First deployment refused");
    auto& active = *career.battle;
    const auto death = rules::apply_tile_damage(active.position, data, {0, 10000, 1}, active.battle,
                                               active.battle_random, active.platform_random, &active.headquarters);
    check(death.status == rules::TileDamageStatus::applied && death.died && !active.position.tiles[0].unit &&
              rules::owns_commander(active.headquarters, 1) && active.headquarters.reserve_commanders.contains(1),
          "Actual damage death lost headquarters commander ownership");
    const auto after_death = career;
    check(!runtime::can_deploy_commander(career, 1, 1) &&
              !runtime::deploy_commander(career, data, 1, 1) && career == after_death &&
              runtime::can_deploy_commander(career, 1, 2),
          "Dead HQ commander became eligible below the six-person limit");
    for (int id = 2; id <= 6; ++id)
        check(runtime::deploy_commander(career, data, id - 1, id), "First six commanders should deploy");
    const auto six_deployed = career;
    check(!runtime::can_deploy_commander(career, 6, 7) &&
              !runtime::deploy_commander(career, data, 6, 7) && career == six_deployed,
          "Seventh HQ commander bypassed the original six-person battle limit");
    const auto bytes = persistence::encode_career_save(career, 1, data);
    const auto restored = persistence::decode_career_save(bytes, career.content_id, career.profile_content_id, data);
    check(restored.state == career && !runtime::can_deploy_commander(restored.state, 6, 1) &&
              !runtime::can_deploy_commander(restored.state, 6, 7),
          "Cold snapshot restore lost deployment restrictions");
    runtime::restore_battle_entry_units(*career.battle, data);
    check(career.battle->position.countries.at(0).headquarters_deployments ==
              std::vector<std::int32_t>({1, 2, 3, 4, 5, 6}),
          "Battle entry removed dead but owned commander from used list");
    check(runtime::regroup_commander(career, data, 2, 3), "Deployment fixture regroup failed");
    const auto manual = runtime::restore_career_battle(career, six_deployed);
    check(manual.battle->position.countries.at(0).headquarters_deployments ==
              std::vector<std::int32_t>({1, 2, 4, 5, 6}) &&
              !manual.battle->position.tiles[2].unit->commander,
          "Manual restore resurrected a consumed headquarters deployment");
    runtime::restore_battle_entry_units(*career.battle, data);
    check(career.battle->position.countries.at(0).headquarters_deployments ==
              std::vector<std::int32_t>({1, 2, 4, 5, 6}) &&
              runtime::deploy_commander(career, data, 6, 7),
          "HQ removal did not release exactly one battle slot in stable order");
    for (const auto& invalid_list : std::vector<std::vector<std::int32_t>>{
             {1, 1}, {1, 2, 3, 4, 5, 6, 7}, {99}}) {
        auto invalid = career;
        invalid.battle->position.countries.at(0).headquarters_deployments = invalid_list;
        rejects([&] { persistence::encode_career_save(invalid, 1, data); },
                persistence::SaveErrorKind::invalid_state);
    }
    runtime::start_career_battle(career, battle(), "next-battle");
    check(career.battle->position.countries.at(0).headquarters_deployments->empty() &&
              runtime::deploy_commander(career, data, 0, 1),
          "New battle retained a previous battle's deployment restriction");
    std::cout << "HQ battle history: eight country capacities, D016 legacy transition, actual death, cold/manual restore, regroup, next battle and invalid lists passed\n";
}
void original_save_rejection(int argc, char **argv) {
    using namespace persistence;
    const fs::path assets = argv[2];
    std::ifstream catalog_input(assets / "combat-catalog.txt");
    check(catalog_input.good(), "Cannot open current combat catalog");
    const auto catalog = content::read_combat_catalog(catalog_input);
    auto read_text = [](const fs::path &path) {
        std::ifstream input(path);
        check(input.good(), "Missing content identity");
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    const auto content_id = read_text(assets / "content-id.txt");
    const auto profile_id = read_text(assets / "profile-content-id.txt");
    const auto valid = decode_career_save(tools::read_file(argv[3]), content_id, profile_id, catalog.definitions);
    const fs::path root = argv[4];
    check(!fs::exists(root) && fs::create_directories(root), "Original rejection test needs a new directory");
    for (int argument = 5; argument < argc; ++argument) {
        const auto original = tools::read_file(argv[argument]);
        rejects([&] { decode_game_save(original, content_id, catalog.definitions); }, SaveErrorKind::corrupt);
        rejects([&] { decode_career_save(original, content_id, profile_id, catalog.definitions); }, SaveErrorKind::corrupt);
        const auto directory = root / std::to_string(argument - 5);
        fs::create_directory(directory);
        const auto copied_slot = directory / "slot-a.ew4save";
        {
            std::ofstream output(copied_slot, std::ios::binary);
            output.write(reinterpret_cast<const char *>(original.data()), static_cast<std::streamsize>(original.size()));
            check(output.good(), "Cannot write isolated reference copy");
        }
        rejects([&] { load_career(directory, content_id, profile_id, catalog.definitions); }, SaveErrorKind::corrupt);
        rejects([&] { save_career(directory, valid.state, catalog.definitions, 0); }, SaveErrorKind::corrupt);
        check(tools::read_file(copied_slot) == original && tools::read_file(argv[argument]) == original,
              "Rejected original copy or source was modified");
        check(!fs::exists(directory / "slot-b.ew4save") && !fs::exists(directory / "slot.pending"),
              "Rejected original data created a replacement record");
        std::cout << "Original-format rejection preserved input " << argument - 5 << ": " << original.size() << " bytes\n";
    }
    const auto independent = root / "independent-positive-control";
    fs::create_directory(independent);
    check(save_career(independent, valid.state, catalog.definitions, 0) == 1,
          "Current independent career was incorrectly refused");
    const auto restored = load_career(independent, content_id, profile_id, catalog.definitions);
    check(restored.saved && restored.saved->state == valid.state, "Independent positive-control state changed");
}
void deployment_asset_fixture(int argc, char** argv) {
    const fs::path assets = argv[2];
    auto read_text = [](const fs::path& path) {
        std::ifstream input(path);
        check(input.good(), "Missing deployment fixture input");
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    std::istringstream definitions_input(read_text(assets / "combat-catalog.txt"));
    const auto catalog = content::read_combat_catalog(definitions_input);
    auto career = persistence::decode_career_save(tools::read_file(argv[3]), read_text(assets / "content-id.txt"),
                                                 read_text(assets / "profile-content-id.txt"), catalog.definitions).state;
    const fs::path output = argv[4];
    check(!fs::exists(output), "Deployment fixture output already exists");
    if (std::string(argv[1]) == "--deployment-capacity-upgrade") {
        check(career.battle.has_value(), "Capacity migration requires an existing battle");
        const auto before = career;
        const auto suffix = career.battle_slot.find(".btl");
        check(suffix != std::string::npos, "Capacity migration has no exact scenario identity");
        const auto initial = reference::read_battle_data(
            tools::read_file(assets / career.battle_slot.substr(0, suffix + 4)), reference::PayloadKind::scenario);
        const auto world = reference::read_world_map(
            tools::read_file(assets / (initial.header.map_id() == 1 ? "europe.bin" : "america.bin")));
        check(runtime::restore_initial_battle_content(*career.battle, initial, world, catalog),
              "Pre-capacity schema did not restore its exact scenario metadata");
        const auto initial_position = content::initialize_combat_snapshot(initial, world, catalog);
        auto unchanged = career;
        for (auto& [id, country] : unchanged.battle->position.countries) {
            check(!before.battle->position.countries.at(id).headquarters_deployment_capacity &&
                      country.headquarters_deployment_capacity == initial_position.countries.at(id).headquarters_deployment_capacity,
                  "Existing battle did not recover its exact scenario country's capacity");
            country.headquarters_deployment_capacity.reset();
        }
        check(unchanged == before, "Capacity migration changed history, progress, headquarters or RNG");
        check(!runtime::restore_initial_battle_content(*career.battle, initial, world, catalog),
              "Capacity restoration is not idempotent");
        const auto source = tools::read_file(argv[3]);
        const auto old = persistence::decode_career_save(source, career.content_id, career.profile_content_id,
                                                        catalog.definitions);
        fs::create_directories(output);
        fs::copy_file(argv[3], output / "slot-a.ew4save");
        persistence::save_career(output, career, catalog.definitions, old.generation);
        const auto restored = persistence::load_career(output, career.content_id, career.profile_content_id,
                                                      catalog.definitions);
        const auto backup = output / ("format-v" + std::to_string(old.format_version) + "-generation-" +
                                      std::to_string(old.generation) + ".ew4save");
        check(restored.saved && restored.saved->format_version == persistence::current_career_format &&
                  restored.saved->state == career && tools::read_file(backup) == source &&
                  tools::read_file(argv[3]) == source,
              "Capacity migration changed state, source or original-byte backup");
        std::cout << "Scenario capacity restored; deployment history, complete career and original bytes preserved\n";
        return;
    }
    if (std::string(argv[1]) == "--deployment-legacy") {
        check(career.battle.has_value(), "Legacy deployment case requires a battle");
        for (const auto& [id, country] : career.battle->position.countries)
            check(!country.headquarters_deployments, "Legacy schema invented a known deployment history");
        const auto source = tools::read_file(argv[3]);
        const auto old = persistence::decode_career_save(source, career.content_id, career.profile_content_id,
                                                        catalog.definitions);
        check(old.format_version < 12, "Legacy case requires a pre-history career schema");
        fs::create_directories(output);
        fs::copy_file(argv[3], output / "slot-a.ew4save");
        persistence::save_career(output, career, catalog.definitions, old.generation);
        const auto restored = persistence::load_career(output, career.content_id, career.profile_content_id,
                                                      catalog.definitions);
        const auto backup = output / ("format-v" + std::to_string(old.format_version) + "-generation-" +
                                      std::to_string(old.generation) + ".ew4save");
        check(restored.saved && restored.saved->format_version == persistence::current_career_format &&
                  restored.saved->state == career && tools::read_file(backup) == source &&
                  tools::read_file(argv[3]) == source,
              "Legacy migration changed state, source or original-byte backup");
        std::cout << "Legacy deployment history remains unknown; full state and original-byte backup preserved\n";
        return;
    }
    if (argc == 7) {
        const int tile = std::stoi(argv[5]);
        const int commander = std::stoi(argv[6]);
        check(runtime::deploy_commander(career, catalog.definitions, tile, commander),
              "Expected UI deployment was refused");
    } else {
        // Controlled QA profile. Start a genuinely new battle; never reconstruct
        // missing history for the supplied old battle or alter its source file.
        career.battle.reset();
        career.idle_headquarters = {};
        career.conquest_result.reset();
        career.unlocked_commander_slots = 7;
        std::istringstream offers_input(read_text(assets / "recruitment.txt"));
        const auto offers = runtime::read_recruitment_catalog(offers_input);
        auto& hq = career.idle_headquarters;
        for (const auto& [id, price] : offers.medal_prices) {
            if (hq.commander_roster.size() == 7) break;
            hq.commander_roster.push_back(id);
            hq.reserve_commanders.emplace(id, rules::make_headquarters_commander(catalog.definitions, id));
        }
        check(hq.commander_roster.size() == 7, "Not enough HQ definitions for deployment fixture");
        const bool conquest_fixture = std::string(argv[1]) == "--deployment-country";
        const std::string scenario_file = conquest_fixture ? "conquest1.btl" : "campaign1_01.btl";
        const auto initial = reference::read_battle_data(tools::read_file(assets / scenario_file),
                                                        reference::PayloadKind::scenario);
        const auto world = reference::read_world_map(tools::read_file(assets / "europe.bin"));
        auto battle = runtime::new_game(initial, world, catalog, career.content_id,
                                       conquest_fixture ? 2 : 1, conquest_fixture ? 0 : -1, 1);
        for (int i = 0; battle.turn.prompt != rules::TurnPrompt::none && i < 10; ++i)
            rules::acknowledge_turn_prompt(battle.position, catalog.definitions, battle.battle,
                                           battle.turn, battle.battle_random);
        check(battle.turn.prompt == rules::TurnPrompt::none, "Deployment fixture has pending opening prompt");
        runtime::start_career_battle(career, std::move(battle), scenario_file);
        if (conquest_fixture) career.active_conquest_file = scenario_file;
        else career.active_campaign_file = scenario_file;
        std::istringstream campaign_input(read_text(assets / "campaigns.txt"));
        const auto campaigns = runtime::read_campaign_catalog(campaign_input, read_text(assets / "campaign-content-id.txt"));
        runtime::synchronize_campaign_technology(career, campaigns);
        auto& state = *career.battle;
        const auto roster = state.headquarters.commander_roster;
        int tile_id = -1;
        for (std::size_t tile = 0; tile < state.position.tiles.size(); ++tile)
            if (runtime::can_deploy_commander(career, static_cast<int>(tile), roster[0]) &&
                state.position.tiles[tile].terrain_id != 1) {
                tile_id = static_cast<int>(tile);
                break;
            }
        check(tile_id >= 0, "No own blank unit for controlled deployment fixture");
        const auto plain_unit = *state.position.tiles[tile_id].unit;
        const int used_before = conquest_fixture ? 2 : 5;
        check(state.position.countries.at(state.turn.current_country).headquarters_deployment_capacity == used_before + 1,
              "Frozen scenario country capacity differs from independent observation");
        for (int index = 0; index < used_before; ++index) {
            check(runtime::deploy_commander(career, catalog.definitions, tile_id, roster[index]), "Fixture deployment failed");
            const auto death = rules::apply_tile_damage(state.position, catalog.definitions, {tile_id, 10000, {}},
                                                       state.battle, state.battle_random, state.platform_random,
                                                       &state.headquarters);
            check(death.died && !state.position.tiles[tile_id].unit, "Fixture death failed");
            auto replacement = plain_unit;
            replacement.identity = rules::allocate_unit_identity(state.position);
            state.position.tiles[tile_id].unit = replacement;
        }
        std::cout << "Controlled new battle target " << tile_id << " roster";
        for (int id : roster) std::cout << ' ' << id;
        std::cout << "; first " << used_before << " used and dead, next two remain unused\n";
    }
    const auto bytes = persistence::encode_career_save(career, 1, catalog.definitions);
    check(persistence::decode_career_save(bytes, career.content_id, career.profile_content_id,
                                         catalog.definitions).state == career, "Deployment fixture full roundtrip failed");
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    check(file.good(), "Cannot write deployment fixture");
}
void viewport_slots(const fs::path &root) {
    using namespace persistence;
    const auto d = definitions();
    auto campaign = runtime::new_career("battle-test", "profile-test");
    rejects([&] { encode_career_save(campaign, 1, d, BattleViewport{10, 20, .5f}); },
            SaveErrorKind::invalid_state);
    runtime::start_career_battle(campaign, battle(), "viewport-campaign");
    const BattleViewport first{1100.25f, 1818.5f, .75f};
    const BattleViewport second{1450, 1900, .5f};
    fs::create_directories(root / "current");
    save_career(root / "current", campaign, d, 0, {}, first);
    auto changed = campaign;
    changed.battle->position.countries.at(0).resources.money += 1;
    for (auto stage : {SaveStage::pending_written, SaveStage::pending_flushed}) {
        bool interrupted = false;
        try {
            save_career(root / "current", changed, d, 1, [&](SaveStage actual) {
                if (actual == stage) throw std::runtime_error("viewport interruption");
            }, second);
        } catch (const std::runtime_error &) {
            interrupted = true;
        }
        const auto loaded = load_career(root / "current", campaign.content_id, campaign.profile_content_id, d);
        check(interrupted && loaded.saved->generation == 1 && loaded.saved->state == campaign &&
                  loaded.saved->viewport == first && loaded.interrupted_write_present,
              "Interrupted write separated the saved view from its battle");
    }
    save_career(root / "current", changed, d, 1, {}, second);
    const auto committed = load_career(root / "current", campaign.content_id, campaign.profile_content_id, d);
    check(committed.saved->state == changed && committed.saved->viewport == second,
          "View and battle did not commit together");
    const auto slots = root / "slots";
    save_battle_slot(slots, 1, campaign, d, 0, first);
    save_battle_slot(slots, 2, changed, d, 0, second);
    auto one = load_battle_slot(slots, 1, 1, campaign.content_id, campaign.profile_content_id, d);
    auto two = load_battle_slot(slots, 1, 2, campaign.content_id, campaign.profile_content_id, d);
    check(one.saved->viewport == first && two.saved->viewport == second &&
              one.saved->state == campaign && two.saved->state == changed,
          "Manual slots borrowed another slot's viewport");
    preserve_suspended_battle(slots, campaign, 2, d, first);
    preserve_suspended_battle(slots, campaign, 2, d, second);
    const auto suspended = load_battle_slot(slots, 1, 0, campaign.content_id, campaign.profile_content_id, d);
    check(suspended.saved->state == campaign && suspended.saved->viewport == second &&
              suspended.saved->generation == 2,
          "Suspended mode ignored a view-only change");
    auto conquest = battle();
    conquest.battle.game_mode = 2;
    runtime::start_career_battle(changed, conquest, "viewport-conquest");
    save_career(root / "current", changed, d, 2);
    const auto fresh = load_career(root / "current", campaign.content_id, campaign.profile_content_id, d);
    check(fresh.saved->state == changed && !fresh.saved->viewport,
          "New battle inherited the outgoing map's view");
    std::cout << "Viewport metadata, interrupted publication, manual slots and suspended modes passed\n";
}
int main(int argc, char **argv) {
    try {
        if (((argc == 5 || argc == 7) && std::string(argv[1]) == "--deployment-assets") ||
            (argc == 5 && std::string(argv[1]) == "--deployment-country") ||
            (argc == 5 && (std::string(argv[1]) == "--deployment-legacy" ||
                           std::string(argv[1]) == "--deployment-capacity-upgrade")))
            deployment_asset_fixture(argc, argv);
        else if (argc == 2 && std::string(argv[1]) == "--deployment-boundaries")
            deployment_boundaries();
        else if (argc >= 6 && std::string(argv[1]) == "--original-rejection")
            original_save_rejection(argc, argv);
        else if (argc == 3 && std::string(argv[1]) == "--assets")
            real_content(argv[2]);
        else {
            check(argc == 2, "Usage: career-test <new evidence directory> | --assets <staged assets>");
            const auto root =
                fs::path(argv[1]) / std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            embedded(root);
            manual_slots(root / "manual");
            viewport_slots(root / "viewport");
            deployment_boundaries();
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
