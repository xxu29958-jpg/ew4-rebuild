#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "runtime/achievements.hpp"
#include "runtime/conquest_progress.hpp"
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void require(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    require(bool(input), "Missing achievement input");
    std::ostringstream output; output << input.rdbuf(); return output.str();
}
runtime::CampaignCatalog fixture_catalog() {
    auto scenario = [](int line, int mission, bool alternate = false) {
        runtime::CampaignScenario entry{};
        entry.line = line;
        entry.mission = mission;
        entry.alternate = alternate;
        return entry;
    };
    runtime::CampaignCatalog catalog{"achievements-test", {}};
    catalog.scenarios["first"] = scenario(0, 0);
    catalog.scenarios["second"] = scenario(0, 1);
    catalog.scenarios["other-line"] = scenario(1, 0);
    catalog.scenarios["alternate"] = scenario(0, 0, true);
    return catalog;
}
runtime::CareerState fixture_career() {
    runtime::CareerState career;
    career.campaign = runtime::CampaignProgress{"achievements-test", {}};
    return career;
}
void basic() {
    const auto catalog = fixture_catalog();
    auto career = fixture_career();
    career.campaign->lines[0][0].best_stars = 5;
    career.campaign->lines[0][1].best_stars = 3;
    career.campaign->lines[7][19].best_stars = 4;
    career.inventory.slots[0].quantity = 1;
    rules::CommanderSnapshot commander{};
    commander.definition_id = 42;
    commander.headquarters_owned = true;
    career.idle_headquarters.commander_roster = {42};
    career.idle_headquarters.reserve_commanders.emplace(42, commander);
    auto before = career;
    const auto summary = runtime::career_achievements(career, catalog);
    require(summary == runtime::AchievementSummary{12,15,7,30,3,240},
            "Profile rating, lifetime stars or alternate mission denominator incorrect");
    require(career == before, "Achievement read mutated career");

    career.battle.emplace();
    career.battle->headquarters = career.idle_headquarters;
    career.idle_headquarters = {};
    career.battle->headquarters.reserve_commanders.clear();
    career.battle->position.tiles.resize(2);
    career.battle->position.tiles[0].unit.emplace();
    career.battle->position.tiles[0].unit->commander = commander;
    career.battle->position.tiles[1].unit.emplace();
    commander.definition_id = 9;
    commander.headquarters_owned = false;
    commander.rank = 14;
    career.battle->position.tiles[1].unit->commander = commander;
    before = career;
    require(runtime::career_achievements(career, catalog) == summary,
            "Deployed HQ commander lost or ordinary scenario commander counted");
    require(career == before, "Battle or RNG changed while reading achievements");
    career.battle->position.tiles[0].unit->commander.reset();
    bool rejected = false;
    try { (void)runtime::career_achievements(career, catalog); }
    catch (const std::invalid_argument &) { rejected = true; }
    require(rejected, "Missing HQ owner silently became zero achievement score");
    career = fixture_career();
    career.campaign.reset();
    rejected = false;
    try { (void)runtime::career_achievements(career, catalog); }
    catch (const std::invalid_argument &) { rejected = true; }
    require(rejected, "Missing campaign progress silently became zero stars");
    std::cout << "PASS: lifetime stars, alternate missions, reserve/deployed ownership, state/RNG and explicit gaps\n";
}
void reference(const fs::path &path) {
    std::istringstream input(text(path));
    std::string tag;
    int version;
    require(bool(input >> tag >> version) && tag == "EW4-ACHIEVEMENTS" && version == 1, "Original header");
    const auto catalog = fixture_catalog();
    int rosters = 0, stars = 0;
    while (input >> tag && tag != "END") {
        auto career = fixture_career();
        int id;
        require(bool(input >> id), "Missing original case id");
        if (tag == "ROSTER") {
            int count;
            require(bool(input >> count) && count >= 0 && count <= 12, "Invalid original roster count");
            for (int i = 0; i < count; ++i) {
                rules::CommanderSnapshot commander{};
                require(bool(input >> commander.definition_id >> commander.rank >> commander.nobility_rank >>
                             commander.rank_experience >> commander.nobility_experience), "Original commander input");
                commander.headquarters_owned = true;
                career.idle_headquarters.commander_roster.push_back(commander.definition_id);
                career.idle_headquarters.reserve_commanders.emplace(commander.definition_id, commander);
            }
            runtime::AchievementSummary expected{0,15};
            require(bool(input >> expected.military_level >> expected.military_score >> expected.nobility_level >>
                         expected.nobility_score), "Original rating output");
            const auto actual = runtime::career_achievements(career, catalog);
            if (actual != expected) throw std::runtime_error("Original rating mismatch in case " + std::to_string(id));
            ++rosters;
        } else if (tag == "STARS") {
            for (auto &line : career.campaign->lines)
                for (auto &mission : line)
                    require(bool(input >> mission.best_stars), "Original star input");
            int expected;
            require(bool(input >> expected), "Original star output");
            require(runtime::career_achievements(career,catalog).earned_stars == expected, "Original star sum mismatch");
            ++stars;
        } else throw std::runtime_error("Unknown original observation row");
    }
    require(tag == "END" && rosters == 108 && stars == 3, "Incomplete original achievement matrix");
    require(!(input >> tag), "Trailing original achievement data");
    std::cout << "PASS: " << rosters << " original roster ratings and " << stars << " original star totals\n";
}
runtime::CareerState read_career(const fs::path &assets, const fs::path &path) {
    std::istringstream definitions(text(assets / "combat-catalog.txt"));
    const auto catalog = content::read_combat_catalog(definitions);
    return persistence::decode_career_save(tools::read_file(path),text(assets/"content-id.txt"),
                                          text(assets/"profile-content-id.txt"),catalog.definitions).state;
}
void report(const fs::path &assets, const fs::path &path) {
    const auto career = read_career(assets,path);
    std::istringstream input(text(assets / "campaigns.txt"));
    const auto campaigns = runtime::read_campaign_catalog(input,text(assets/"campaign-content-id.txt"));
    const auto result = runtime::career_achievements(career,campaigns);
    std::cout << "{\"stars\":[" << result.earned_stars << ',' << result.available_stars
              << "],\"military\":[" << result.military_level << ',' << result.military_score
              << "],\"nobility\":[" << result.nobility_level << ',' << result.nobility_score << "]}\n";
}
int main(int argc,char **argv) {
    try {
        if (argc == 6 && std::string(argv[1]) == "--claim") {
            auto expected = read_career(argv[2],argv[3]);
            std::istringstream definitions(text(fs::path(argv[2])/"combat-catalog.txt"));
            const auto catalog = content::read_combat_catalog(definitions);
            std::istringstream input(text(fs::path(argv[2])/"conquests.txt"));
            const auto conquests = runtime::read_conquest_catalog(input,text(fs::path(argv[2])/"conquest-content-id.txt"));
            require(runtime::claim_princess(expected,catalog.definitions,conquests,std::stoi(argv[5])),
                    "Expected collection claim was rejected");
            require(expected == read_career(argv[2],argv[4]), "Collection flow differs from one princess claim");
            std::cout << "PASS: collection flow matches exactly one claim, all other career state preserved\n";
        } else if (argc == 5 && std::string(argv[1]) == "--same") {
            require(read_career(argv[2],argv[3]) == read_career(argv[2],argv[4]),
                    "Read-only achievement flow changed complete career state");
            std::cout << "PASS: complete career unchanged, including absent battle, HQ, progress and RNG\n";
        } else if (argc == 4 && std::string(argv[1]) == "--read") report(argv[2],argv[3]);
        else {
            basic();
            if (argc == 3 && std::string(argv[1]) == "--reference") reference(argv[2]);
            else require(argc == 1,"Expected --reference matrix, --read assets career-save or --same assets before after");
        }
    } catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
