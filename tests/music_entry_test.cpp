#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
std::string text(const fs::path &p) {
    std::ifstream in(p);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
struct Fixture {
    fs::path assets;
    content::CombatCatalog content;
    runtime::CampaignCatalog campaigns;
    runtime::ConquestCatalog conquests;
    std::string pack, profile;
    Fixture(fs::path path) : assets(std::move(path)) {
        std::istringstream c(text(assets / "combat-catalog.txt")), p(text(assets / "campaigns.txt")),
            q(text(assets / "conquests.txt"));
        content = content::read_combat_catalog(c);
        campaigns = runtime::read_campaign_catalog(p, text(assets / "campaign-content-id.txt"));
        conquests = runtime::read_conquest_catalog(q, text(assets / "conquest-content-id.txt"));
        pack = text(assets / "content-id.txt");
        profile = text(assets / "profile-content-id.txt");
    }
    runtime::CareerState load(const fs::path &path) {
        return persistence::decode_career_save(tools::read_file(path), pack, profile, content.definitions).state;
    }
    runtime::GameState battle(const fs::path &path) {
        return persistence::decode_game_save(tools::read_file(path), pack, content.definitions).state;
    }
};
void qualify(Fixture &f, runtime::CareerState career, const fs::path &reference, const fs::path &output) {
    std::ifstream input(reference);
    std::string tag;
    int version, count = 0;
    check(bool(input >> tag >> version) && tag == "EW4-MUSIC-RANDOM" && version == 1, "Reference header");
    while (input >> tag && tag == "SEED") {
        std::uint32_t seed;
        int track, next, later;
        check(bool(input >> seed >> track >> next >> later), "Reference framing");
        auto battle = *career.battle;
        battle.platform_random = rules::PlatformRandom(seed);
        auto expected = battle;
        expected.platform_random.next(); // Independently specified one and only one shared-stream draw.
        const auto music = runtime::select_battle_music(battle);
        check(music == "battle" + std::to_string(track) + ".mp3" && battle == expected,
              "Original music or complete battle mutation differs");
        check(battle.platform_random.next() == next && battle.platform_random.next() == later,
              "Music did not consume the original shared rand stream exactly once");
        ++count;
    }
    check(tag == "END" && count == 8, "Reference cases missing");
    check(!fs::exists(output), "Output exists");
    fs::create_directories(output);
    fs::create_directory(output / "history");
    fs::create_directory(output / "career");
    persistence::save_game(output / "history", *career.battle, f.content.definitions, 0);
    const auto generation = persistence::save_career(output / "career", career, f.content.definitions, 0);
    const auto original = career;
    auto candidate = career;
    runtime::select_battle_music(*candidate.battle);
    fs::create_directory(output / "career/slot.pending");
    bool failed = false;
    try {
        persistence::save_career(output / "career", candidate, f.content.definitions, generation);
    } catch (const persistence::SaveError &) {
        failed = true;
    }
    check(failed && career == original &&
              persistence::load_career(output / "career", f.pack, f.profile, f.content.definitions).saved->state ==
                  original,
          "Rejected music entry changed the authoritative or durable state");
    check(fs::remove(output / "career/slot.pending"), "Remove only the injected empty directory");
    persistence::save_career(output / "career", candidate, f.content.definitions, generation);
    check(persistence::load_career(output / "career", f.pack, f.profile, f.content.definitions).saved->state ==
              candidate,
          "Successful retry changed the chosen entry state");
    std::cout << "8 original shared-RNG cases match; one-draw complete state, failed write and retry preserved\n";
}
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--qualify-entry-rng") {
            std::ifstream in(argv[2]);
            std::string header;
            int version = 0, count = 0;
            check(bool(in >> header >> version) && header == "EW4-ENTRY-RANDOM" && version == 1, "Entry oracle header");
            while (in >> header && header == "CASE") {
                std::uint32_t initial;
                int previous_music, tip, seed, music;
                check(bool(in >> initial >> previous_music >> tip >> seed >> music), "Entry oracle row");
                runtime::GameState game;
                game.platform_random = rules::PlatformRandom(initial);
                check(game.platform_random.next() == previous_music, "Original previous music stream");
                const auto unchanged_battle = game.battle_random.state();
                auto independently_advanced = game.platform_random;
                check(independently_advanced.next() == tip && independently_advanced.next() == seed,
                      "Original tip and constructor seed differ");
                runtime::prepare_battle_entry_random(game);
                auto after_entry = game.platform_random;
                check(after_entry.next() == music, "Original first draw after constructor reseed differs");
                check(runtime::select_battle_music(game) == "battle" + std::to_string(music % 4 + 1) + ".mp3" &&
                      game.platform_random.state() == after_entry.state() && game.battle_random.state() == unchanged_battle,
                      "Entry consumed extra draws or changed BattleRandom");
                ++count;
            }
            check(header == "END" && count == 2, "Both original manual load and new-game entry cases required");
            std::cout << "2 original entry sequences match tip draw, constructor reseed, music and retained BattleRandom\n";
            return 0;
        }
        check(argc >= 5, "Expected mode, assets and input paths");
        Fixture f(argv[2]);
        const std::string mode = argv[1];
        if (mode == "--prepare-resume")
            throw std::runtime_error("Historical phase75 one-draw preparation retired: entry now includes constructor reseeding");
        if (mode == "--qualify") {
            check(argc == 6, "Qualification arguments");
            qualify(f, f.load(argv[3]), argv[4], argv[5]);
            return 0;
        }
        if (mode == "--manual") {
            check(argc == 6, "Expected assets, current career, saved slot, loaded career");
            auto expected = runtime::restore_career_battle(f.load(argv[3]), f.load(argv[4]));
            runtime::prepare_battle_entry_random(*expected.battle);
            runtime::restore_battle_entry_units(*expected.battle, f.content.definitions);
            runtime::select_battle_music(*expected.battle);
            check(expected == f.load(argv[5]), "Manual load differs from battle-only restore and current globals");
            std::cout << "Complete manual-load career matches, including current globals, HQ bindings and entry RNG\n";
            return 0;
        }
        if (mode == "--history") {
            auto expected = f.battle(argv[3]);
            runtime::prepare_battle_entry_random(expected);
            runtime::restore_battle_entry_units(expected, f.content.definitions);
            expected.platform_random.next();
            check(expected == f.battle(argv[4]), "Historical entry differs from unit reload and music draw");
            std::cout << "Complete historical battle matches constructor reseed, unit reload and music\n";
            return 0;
        }
        auto expected = f.load(argv[3]);
        const auto actual = f.load(argv[4]);
        runtime::GameRandom incoming;
        if (expected.battle) {
            incoming = {expected.battle->battle_random, expected.battle->platform_random};
        } else {
            incoming.platform.restore(expected.inventory.idle_random);
        }
        if (mode == "--cold-entry" || mode == "--cold-new") {
            incoming = {rules::BattleRandom{}, rules::PlatformRandom{}};
        }
        if (mode == "--tutorial-new") {
            // The observed original enters music before executing rand seed 100;
            // the tutorial's exit transfers those streams, not its battlefield.
            runtime::GameState temporary;
            temporary.platform_random = incoming.platform;
            runtime::prepare_battle_entry_random(temporary);
            runtime::select_battle_music(temporary);
            incoming.platform = temporary.platform_random;
            incoming.battle.seed(100);
        }
        if (expected.battle) {
            expected.battle->battle_random = incoming.battle;
            expected.battle->platform_random = incoming.platform;
        } else {
            expected.inventory.idle_random = incoming.platform.state();
        }
        const bool starting = mode == "--new" || mode == "--cold-new" || mode == "--tutorial-new";
        if (starting) {
            const auto file = actual.battle_slot.substr(0, actual.battle_slot.find(".btl") + 4);
            const auto data =
                reference::read_battle_data(tools::read_file(f.assets / file), reference::PayloadKind::scenario);
            const auto world = reference::read_world_map(
                tools::read_file(f.assets / (data.header.map_id() == 1 ? "europe.bin" : "america.bin")));
            const int game_mode = actual.battle->battle.game_mode;
            const int player = actual.battle->turn.current_country;
            const auto *technology =
                game_mode == 1 ? &expected.technology->levels.at(f.campaigns.scenarios.at(file).line) : nullptr;
            auto next = runtime::new_game(data, world, f.content, f.pack, game_mode, player,
                incoming, technology);
            runtime::settle_campaign_battle(expected, f.campaigns);
            runtime::settle_conquest_battle(expected, f.conquests);
            if (game_mode == 1)
                runtime::start_campaign_battle(expected, std::move(next), actual.battle_slot, f.campaigns, file);
            else if (game_mode == 2)
                runtime::start_conquest_battle(expected, std::move(next), actual.battle_slot, f.conquests, file);
            else
                runtime::start_career_battle(expected, std::move(next), actual.battle_slot);
        } else {
            check(mode == "--entry" || mode == "--cold-entry", "Unknown mode");
        }
        const int count = argc == 6 ? std::stoi(argv[5]) : 1;
        std::string music;
        for (int i = 0; i < count; ++i) {
            runtime::prepare_battle_entry_random(*expected.battle);
            if (!starting)
                runtime::restore_battle_entry_units(*expected.battle, f.content.definitions);
            music = "battle" + std::to_string(expected.battle->platform_random.next() % 4 + 1) + ".mp3";
        }
        if (expected != actual) {
            std::cerr << "Entry differences: inventory=" << (expected.inventory != actual.inventory)
                      << " campaign=" << (expected.campaign != actual.campaign)
                      << " conquest=" << (expected.conquest != actual.conquest)
                      << " academy=" << (expected.academy != actual.academy)
                      << " technology=" << (expected.technology != actual.technology) << '\n';
            if (expected.battle && actual.battle) {
                const auto &a = *expected.battle, &b = *actual.battle;
                std::cerr << "Battle differences: position=" << (a.position != b.position)
                          << " rules=" << (a.battle != b.battle) << " turn=" << (a.turn != b.turn)
                          << " headquarters=" << (a.headquarters != b.headquarters)
                          << " shops=" << (a.item_shops != b.item_shops)
                          << " battle_random=" << (a.battle_random.state() != b.battle_random.state())
                          << " platform_random=" << (a.platform_random.state() != b.platform_random.state()) << '\n';
            }
            throw std::runtime_error("Entry complete state or shared draw count differs");
        }
        std::cout << "Complete career states match; draws=" << count << " music=" << music << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
