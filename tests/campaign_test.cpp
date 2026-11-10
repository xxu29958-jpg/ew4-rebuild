#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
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
std::string text(const fs::path &path) {
    std::ifstream file(path);
    std::ostringstream value;
    value << file.rdbuf();
    return value.str();
}
runtime::CampaignCatalog catalog() {
    runtime::CampaignCatalog c{"campaign-test", {}};
    for (int line = 0; line < 6; ++line)
        for (int mission = 0; mission < 7; ++mission)
            c.scenarios[std::to_string(line) + "-" + std::to_string(mission)] = {
                line, mission, mission == 4 || mission == 5, false, false, 22, 8, mission == 5 ? "rus" : "tur"};
    return c;
}
rules::CombatDefinitions definitions() {
    rules::CombatDefinitions d;
    d.armies = {{0, rules::ArmyCategory::infantry, 0, 40, 40, 0, 1, 1, 100, 6, 0}};
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    return d;
}
runtime::GameState battle() {
    runtime::GameState b;
    b.content_id = "battle-test";
    b.position.grid = {2, 1};
    b.position.tiles.resize(2);
    b.position.countries[0] = {0, false, 0};
    b.position.countries[0].name = "tur";
    b.position.countries[1] = {1, true, 0};
    for (int i = 0; i < 2; ++i) {
        auto &tile = b.position.tiles[i];
        tile.active = true;
        tile.country = i;
        b.position.countries[i].territory_order = {i};
        tile.unit = rules::CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
        tile.unit->identity = rules::allocate_unit_identity(b.position);
        tile.unit->movement = 6;
    }
    b.battle = {1, 1, 22, 0, {}};
    b.turn.current_country = 0;
    b.bounds = {0, 0, 2, 1};
    b.battle_random.seed(123);
    b.platform_random = rules::PlatformRandom(92);
    return b;
}
void reference_cases(const fs::path &path) {
    std::ifstream input(path);
    std::string tag;
    int version;
    input >> tag >> version;
    check(tag == "EW4-CAMPAIGN-REFERENCE" && version == 1, "Reference header");
    int count = 0;
    while (input >> tag && tag != "END") {
        int round, old, won, optional, branch, rating, best, delta, medals, earned;
        unsigned unlocked, hidden;
        check(bool(input >> round >> old >> won >> optional >> branch >> rating >> best >> delta >> medals >>
                   earned >> unlocked >> hidden),
              "Incomplete original sample");
        auto defs = catalog();
        defs.scenarios.at("0-3").branch = branch != 0;
        auto c = runtime::new_career("battle-test", "profile-test");
        runtime::initialize_campaign_progress(c, defs);
        c.campaign->lines[0][3].unlocked = true;
        c.campaign->lines[0][3].best_stars = old;
        c.idle_headquarters.medals = 105;
        auto b = battle();
        b.battle.round = round;
        b.battle.player_won = bool(won);
        b.position.countries[0].name = branch == 2 ? "rus" : branch == 3 ? "gbr" : "tur";
        b.position.tiles[1].objective = optional == 1 ? 2 : 0;
        b.position.tiles[1].unit->objective = optional == 2 ? 2 : 0;
        runtime::start_campaign_battle(c, b, "reference", defs, "0-3");
        check(runtime::settle_campaign_battle(c, defs), "Terminal state was not settled");
        const auto &result = *c.campaign_result;
        const auto &line = c.campaign->lines[0];
        unsigned actual_unlocked = 0, actual_hidden = 0;
        for (int i = 0; i < 20; ++i) {
            actual_unlocked |= unsigned(line[i].unlocked) << i;
            actual_hidden |= unsigned(line[i].hidden) << i;
        }
        check(result.stars == rating && line[3].best_stars == best && result.awarded_medals == delta &&
                  runtime::headquarters(c).medals == medals && c.inventory.slots[0].quantity == earned &&
                  actual_unlocked == unlocked && actual_hidden == hidden,
              "Original settlement mismatch");
        const auto settled = c;
        check(!runtime::settle_campaign_battle(c, defs) && settled == c, "Repeated settlement changed state");
        ++count;
    }
    check(tag == "END" && count == 19, "Missing reference cases");
    std::cout << "Matched 19 original campaign settlements: rating, reward, best, star inventory and unlock masks\n";
}
void lifecycle(const fs::path &directory) {
    const auto defs = catalog();
    const auto combat = definitions();
    auto c = runtime::new_career("battle-test", "profile-test");
    runtime::initialize_campaign_progress(c, defs);
    check(runtime::campaign_available(c, defs, "0-0") && runtime::campaign_available(c, defs, "1-0") &&
              !runtime::campaign_available(c, defs, "0-1") && !runtime::campaign_available(c, defs, "2-0"),
          "Fresh campaign gates");
    auto before = c;
    bool denied = false;
    try {
        runtime::start_campaign_battle(c, battle(), "locked", defs, "0-1");
    } catch (const std::invalid_argument &) {
        denied = true;
    }
    check(denied && c == before, "Locked campaign mutated career");
    runtime::start_campaign_battle(c, battle(), "first", defs, "0-0");
    check(!runtime::settle_campaign_battle(c, defs), "Ongoing battle settled");
    const auto root = directory / std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    fs::create_directories(root);
    persistence::save_career(root, c, combat, 0);
    auto winner = c;
    winner.battle->battle.player_won = true;
    check(runtime::settle_campaign_battle(winner, defs), "Winner not settled");
    check(winner.battle->headquarters.medals == 400 && winner.campaign_result->awarded_medals == 50 &&
              runtime::campaign_available(winner, defs, "0-1"),
          "First win reward/unlock");
    for (auto stage : {persistence::SaveStage::pending_written, persistence::SaveStage::pending_flushed}) {
        bool interrupted = false;
        try {
            persistence::save_career(root, winner, combat, 1, [&](auto actual) {
                if (actual == stage) {
                    interrupted = true;
                    throw std::runtime_error("injected interruption");
                }
            });
        } catch (const std::runtime_error &) {
        }
        auto recovered = persistence::load_career(root, c.content_id, c.profile_content_id, combat);
        check(interrupted && recovered.saved->state == c && recovered.interrupted_write_present,
              "Partial reward or unlock survived an interrupted write");
    }
    persistence::save_career(root, winner, combat, 1);
    auto restored = persistence::load_career(root, c.content_id, c.profile_content_id, combat).saved->state;
    check(restored == winner && !runtime::settle_campaign_battle(restored, defs),
          "Winner restore duplicated award");
    runtime::start_campaign_battle(restored, battle(), "repeat", defs, "0-0");
    restored.battle->battle.player_won = true;
    runtime::settle_campaign_battle(restored, defs);
    check(restored.campaign_result->awarded_medals == 0 && restored.battle->headquarters.medals == 400,
          "Replaying full-star mission duplicated award");
    restored.campaign->lines[1][6].best_stars = 1;
    check(runtime::campaign_line_unlocked(*restored.campaign, defs, 2),
          "Second campaign completion did not unlock third");
    check(!runtime::campaign_line_unlocked(*restored.campaign, defs, 3), "Fourth campaign unlocked early");
    restored.campaign->lines[2][6].best_stars = 1;
    check(runtime::campaign_line_unlocked(*restored.campaign, defs, 3), "Preceding campaign completion gate");
    auto hidden_last = defs;
    hidden_last.scenarios.at("0-6").originally_hidden = true;
    auto p = *c.campaign;
    p.lines[0][3].best_stars = 1;
    check(runtime::campaign_line_unlocked(p, hidden_last, 2), "Hidden final mission incorrectly required");
    std::cout << "Campaign lifecycle: locks, atomic reward/unlock writes, restore and duplicate awards passed\n";
}
void real_content(const fs::path &assets, const fs::path &legacy, const fs::path &output) {
    std::ifstream combat_input(assets / "combat-catalog.txt");
    const auto content = content::read_combat_catalog(combat_input);
    std::ifstream campaign_input(assets / "campaigns.txt");
    const auto campaigns =
        runtime::read_campaign_catalog(campaign_input, text(assets / "campaign-content-id.txt"));
    const auto old_bytes = tools::read_file(legacy);
    const auto old = persistence::decode_career_save(old_bytes, text(assets / "content-id.txt"),
                                                     text(assets / "profile-content-id.txt"), content.definitions);
    check(old.format_version == 1 && old.state.battle && old.state.battle->headquarters.medals == 105,
          "Expected qualified v1 development career");
    auto c = old.state;
    runtime::initialize_campaign_progress(c, campaigns);
    auto migrated = c;
    migrated.campaign.reset();
    check(migrated == old.state, "Migration changed preexisting career facts");
    fs::create_directories(output / "migration");
    fs::copy_file(legacy, output / "migration/slot-a.ew4save");
    persistence::save_career(output / "migration", c, content.definitions, old.generation);
    check(tools::read_file(output / "migration" /
                           ("format-v1-generation-" + std::to_string(old.generation) + ".ew4save")) == old_bytes,
          "Legacy bytes not preserved");
    check(persistence::load_career(output / "migration", c.content_id, c.profile_content_id, content.definitions)
                  .saved->state == c,
          "Migrated career did not restore exactly");
    check(campaigns.scenarios.size() == 86 && !campaigns.scenarios.contains("campaign1_02b.btl"),
          "Battle-list membership differs");
    // Controlled near-victory fixture, never represented as a natural full playthrough.
    auto data = reference::read_battle_data(tools::read_file(assets / "campaign1_01.btl"),
                                            reference::PayloadKind::scenario);
    auto world = reference::read_world_map(tools::read_file(assets / "europe.bin"));
    auto b = runtime::new_game(data, world, content, c.content_id, 1, -1, 819);
    while (b.turn.prompt != rules::TurnPrompt::none)
        rules::acknowledge_turn_prompt(b.position, content.definitions, b.battle, b.turn, b.battle_random);
    int source = -1, target = -1;
    for (int id = 0; id < int(b.position.tiles.size()) && source < 0; ++id) {
        const auto &tile = b.position.tiles[id];
        if (!tile.unit || tile.country != b.turn.current_country)
            continue;
        auto targets = rules::attack_targets(b.position, content.definitions, id);
        for (int candidate : targets)
            if (b.position.tiles[candidate].unit) {
                source = id;
                target = candidate;
                break;
            }
    }
    check(source >= 0, "No initial attack for controlled victory");
    const int human_group = b.position.countries.at(b.turn.current_country).relationship_group;
    for (auto &tile : b.position.tiles) {
        if (!tile.country || b.position.countries.at(*tile.country).relationship_group == human_group)
            continue;
        tile.objective = 0;
        if (tile.unit)
            tile.unit->objective = 0;
    }
    b.position.tiles[target].unit->objective = 1;
    b.position.tiles[target].unit->strength = 1;
    b.battle.events.clear();
    check(!rules::refresh_battle_result(b.position, b.battle), "Fixture ended before final attack");
    runtime::start_campaign_battle(c, b, "campaign1_01.btl-controlled-victory", campaigns, "campaign1_01.btl");
    fs::create_directories(output / "fixture");
    persistence::save_career(output / "fixture", c, content.definitions, 0);
    auto &s = *c.battle;
    const auto attack =
        rules::execute_attack(s.position, content.definitions, {s.turn.current_country, source, target, false},
                              s.battle, s.headquarters, s.battle_random, s.platform_random);
    check(attack.status == rules::AttackStatus::applied && s.battle.player_won == true,
          "Actual final attack did not produce victory");
    runtime::settle_campaign_battle(c, campaigns);
    check(c.campaign_result->stars == 5 && c.campaign_result->awarded_medals == 50 &&
              runtime::campaign_available(c, campaigns, "campaign1_02.btl"),
          "Real content settlement failed");
    fs::create_directories(output / "winner");
    persistence::save_career(output / "winner", c, content.definitions, 0);
    check(persistence::load_career(output / "winner", c.content_id, c.profile_content_id, content.definitions)
                  .saved->state == c,
          "Real winner did not restore exactly");
    std::ofstream setup(output / "fixture.json");
    setup << "{\"source\":" << source << ",\"target\":" << target
          << ",\"initial_medals\":" << old.state.battle->headquarters.medals
          << ",\"final_medals\":" << c.battle->headquarters.medals << ",\"stars\":5,\"reward\":50}";
    std::cout << "Real content/v1 migration: exact original fields and backup retained; controlled final attack "
              << source << " -> " << target << ", 5 stars, 50 medals, next mission and exact restore passed\n";
}
void compare_saved(const fs::path &assets, const fs::path &expected, const fs::path &actual) {
    std::ifstream definitions_input(assets / "combat-catalog.txt");
    const auto definitions = content::read_combat_catalog(definitions_input).definitions;
    auto read = [&](const fs::path &path) {
        return persistence::decode_career_save(tools::read_file(path), text(assets / "content-id.txt"),
                                               text(assets / "profile-content-id.txt"), definitions);
    };
    const auto first = read(expected), second = read(actual);
    check(first.state == second.state, "Saved careers differ, including battle/RNG/progress/HQ");
    std::cout << "Exact career state equal; generations " << first.generation << '/' << second.generation
              << "; medals " << runtime::headquarters(second.state).medals << '\n';
}
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--reference")
            reference_cases(argv[2]);
        else if (argc == 5 && std::string(argv[1]) == "--assets")
            real_content(argv[2], argv[3], argv[4]);
        else if (argc == 5 && std::string(argv[1]) == "--compare")
            compare_saved(argv[2], argv[3], argv[4]);
        else {
            check(
                argc == 2,
                "campaign-test <directory> | --reference <samples> | --assets <assets> <v1 career> <new output>");
            lifecycle(argv[1]);
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
