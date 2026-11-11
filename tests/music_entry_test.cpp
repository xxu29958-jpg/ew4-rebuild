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
        if (mode == "--prepare-resume") {
            check(argc == 5, "Expected assets, initial career and new output file");
            const fs::path output = argv[4];
            check(!fs::exists(output), "Fixture output already exists");
            const auto initial = f.load(argv[3]);
            check(initial.battle && initial.battle->battle.game_mode == 2 &&
                  initial.battle->battle.round == 1 && !initial.battle->battle.player_won &&
                  !initial.battle->position.countries.at(initial.battle->turn.current_country).ai_controlled,
                  "Only an initial human conquest state may be prepared");
            auto before_entry = initial;
            // A resumed Android fixture consumes one music draw. Undo exactly
            // that draw in this HOST-ONLY fixture so the observed entry can be
            // compared with a previously qualified deterministic initial state.
            auto random = before_entry.battle->platform_random.state();
            random.rear = (random.rear + 30) % 31;
            random.words[(random.rear + 3) % 31] -= random.words[random.rear];
            before_entry.battle->platform_random.restore(random);
            auto resumed = before_entry;
            runtime::restore_battle_entry_units(*resumed.battle, f.content.definitions);
            runtime::select_battle_music(*resumed.battle);
            check(resumed == initial, "Prepared fixture does not reproduce the complete initial state");
            const auto bytes = persistence::encode_career_save(before_entry, 1, f.content.definitions);
            check(persistence::decode_career_save(bytes, f.pack, f.profile, f.content.definitions).state == before_entry,
                  "Prepared fixture does not survive serialization");
            std::ofstream file(output, std::ios::binary);
            file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            check(bool(file), "Cannot write prepared fixture");
            std::cout << "HOST-ONLY fixed initial-state fixture; one real resume must match the entire input career\n";
            return 0;
        }
        if (mode == "--qualify") {
            check(argc == 6, "Qualification arguments");
            qualify(f, f.load(argv[3]), argv[4], argv[5]);
            return 0;
        }
        if (mode == "--history") {
            auto expected = f.battle(argv[3]);
            runtime::restore_battle_entry_units(expected, f.content.definitions);
            expected.platform_random.next();
            check(expected == f.battle(argv[4]), "Historical entry differs from unit reload and music draw");
            std::cout << "Complete historical battle matches unit reload and one entry draw\n";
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
        for (int i = 0; i < count; ++i) {
            if (mode != "--new")
                runtime::restore_battle_entry_units(*expected.battle, f.content.definitions);
            music = "battle" + std::to_string(expected.battle->platform_random.next() % 4 + 1) + ".mp3";
        }
        check(expected == actual, "Entry complete state or shared draw count differs");
        std::cout << "Complete career states match; draws=" << count << " music=" << music << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
