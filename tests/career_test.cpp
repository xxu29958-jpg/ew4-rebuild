#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "persistence/battle_slots.hpp"
#include "runtime/new_game.hpp"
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
int main(int argc, char **argv) {
    try {
        if (argc >= 6 && std::string(argv[1]) == "--original-rejection")
            original_save_rejection(argc, argv);
        else if (argc == 3 && std::string(argv[1]) == "--assets")
            real_content(argv[2]);
        else {
            check(argc == 2, "Usage: career-test <new evidence directory> | --assets <staged assets>");
            const auto root =
                fs::path(argv[1]) / std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            embedded(root);
            manual_slots(root / "manual");
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
