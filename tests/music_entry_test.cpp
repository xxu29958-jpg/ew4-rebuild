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
        check(argc >= 5, "Expected mode, assets and input paths");
        Fixture f(argv[2]);
        const std::string mode = argv[1];
        if (mode == "--qualify") {
            check(argc == 6, "Qualification arguments");
            qualify(f, f.load(argv[3]), argv[4], argv[5]);
            return 0;
        }
        if (mode == "--history") {
            auto expected = f.battle(argv[3]);
            expected.platform_random.next();
            check(expected == f.battle(argv[4]), "Historical entry altered more than one platform draw");
            std::cout << "Complete historical battle matches one entry draw\n";
            return 0;
        }
        auto expected = f.load(argv[3]);
        const auto actual = f.load(argv[4]);
        if (mode == "--new") {
            const auto file = actual.battle_slot.substr(0, actual.battle_slot.find(".btl") + 4);
            const auto data =
                reference::read_battle_data(tools::read_file(f.assets / file), reference::PayloadKind::scenario);
            const auto world = reference::read_world_map(
                tools::read_file(f.assets / (data.header.map_id() == 1 ? "europe.bin" : "america.bin")));
            const auto seed = static_cast<std::uint32_t>(std::stoull(actual.battle_slot.substr(file.size() + 1)));
            const int game_mode = actual.battle->battle.game_mode;
            const int player = actual.battle->turn.current_country;
            const auto *technology =
                game_mode == 1 ? &expected.technology->levels.at(f.campaigns.scenarios.at(file).line) : nullptr;
            auto next = runtime::new_game(data, world, f.content, f.pack, game_mode, player, seed, technology);
            runtime::settle_campaign_battle(expected, f.campaigns);
            runtime::settle_conquest_battle(expected, f.conquests);
            if (game_mode == 1)
                runtime::start_campaign_battle(expected, std::move(next), actual.battle_slot, f.campaigns, file);
            else if (game_mode == 2)
                runtime::start_conquest_battle(expected, std::move(next), actual.battle_slot, f.conquests, file);
            else
                runtime::start_career_battle(expected, std::move(next), actual.battle_slot);
        } else {
            check(mode == "--entry", "Unknown mode");
        }
        const int count = argc == 6 ? std::stoi(argv[5]) : 1;
        std::string music;
        for (int i = 0; i < count; ++i)
            music = "battle" + std::to_string(expected.battle->platform_random.next() % 4 + 1) + ".mp3";
        check(expected == actual, "Entry complete state or shared draw count differs");
        std::cout << "Complete career states match; draws=" << count << " music=" << music << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
