#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "runtime/new_game.hpp"
#include "runtime/product_grants.hpp"
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
void expected_grant(runtime::CareerState &career, int product) {
    // Independent expected quantities from the eight captured original results.
    static constexpr int medals[] = {385, 1200, 3600, 10000};
    static constexpr int badges[] = {5, 10, 30};
    check(product >= 0 && product < 8, "Invalid expected product");
    if (product < 4) runtime::headquarters(career).medals += medals[product];
    else if (product < 7) career.badges += badges[product - 4];
    else ++career.unlocked_commander_slots;
}
void boundaries() {
    auto career = runtime::new_career("test-content", "test-profile");
    static constexpr int observed[][3] = {
        {735, 1, 4}, {1935, 1, 4}, {5535, 1, 4}, {15535, 1, 4},
        {15535, 6, 4}, {15535, 16, 4}, {15535, 46, 4}, {15535, 46, 5},
    };
    for (int product = 0; product < 8; ++product) {
        auto expected = career;
        expected_grant(expected, product);
        const auto before = career;
        check(runtime::can_grant_product(career, product) && career == before, "Quote mutated state");
        check(runtime::grant_product(career, product) && career == expected, "Grant changed unrelated state");
        check(runtime::headquarters(career).medals == observed[product][0] &&
              career.badges == observed[product][1] && career.unlocked_commander_slots == observed[product][2],
              "Captured original grant sequence differs");
    }
    for (int product : {-1, 8, std::numeric_limits<int>::max()}) {
        const auto before = career;
        check(!runtime::can_grant_product(career, product) && !runtime::grant_product(career, product) &&
              career == before, "Unknown product changed state");
    }
    for (int product = 0; product < 7; ++product) {
        auto edge = career;
        auto &balance = product < 4 ? runtime::headquarters(edge).medals : edge.badges;
        balance = 0;
        expected_grant(edge, product);
        const int quantity = balance;
        balance = std::numeric_limits<std::int32_t>::max() - quantity;
        auto exact_limit = edge;
        expected_grant(exact_limit, product);
        check(runtime::can_grant_product(edge, product) && runtime::grant_product(edge, product) &&
              edge == exact_limit, "Exact upper balance boundary was rejected");
        balance = std::numeric_limits<std::int32_t>::max();
        const auto before = edge;
        check(!runtime::grant_product(edge, product) && edge == before, "Overflow did not preserve state");
        balance = -1;
        const auto invalid = edge;
        check(!runtime::grant_product(edge, product) && edge == invalid, "Negative balance was repaired silently");
    }
    while (career.unlocked_commander_slots < 12)
        check(runtime::grant_product(career, 7), "Next slot not granted");
    const auto full = career;
    check(!runtime::can_grant_product(career, 7) && !runtime::grant_product(career, 7) && career == full,
          "Full roster capacity changed");

    rules::CombatDefinitions defs;
    runtime::RecruitmentCatalog recruits;
    for (int id = 1; id <= 5; ++id) {
        defs.commanders[id] = {{-1, -1, -1, -1}};
        defs.commander_profiles[id] = {0, 0, 0, {}, {-1, -1}};
        recruits.medal_prices[id] = 1;
    }
    auto slots = runtime::new_career("test-content", "test-profile");
    for (int id = 1; id <= 4; ++id)
        check(runtime::recruit_commander(slots, defs, recruits, id), "Initial roster purchase failed");
    const auto four = slots;
    check(!runtime::recruit_commander(slots, defs, recruits, 5) && slots == four, "Fifth commander bypassed capacity");
    check(runtime::grant_product(slots, 7) && runtime::recruit_commander(slots, defs, recruits, 5),
          "New slot was not consumed by recruitment");
    check(runtime::headquarters(slots).commander_roster.size() == 5 && slots.unlocked_commander_slots == 5 &&
          runtime::headquarters(slots).medals == 345, "Fifth commander or bank differs");
    const auto restored = persistence::decode_career_save(persistence::encode_career_save(slots, 1, defs),
        slots.content_id, slots.profile_content_id, defs).state;
    check(restored == slots, "Granted slot or recruited commander was not preserved");
    std::cout << "PASS: original eight grants, rejection boundaries, fifth recruitment and save restoration\n";
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    check(bool(input), "Cannot read fixture metadata");
    std::ostringstream result;
    result << input.rdbuf();
    return result.str();
}
int main(int argc, char **argv) {
    try {
        if (argc == 1) { boundaries(); return 0; }
        const std::string mode = argv[1];
        check((argc == 6 && mode == "--compare") || (argc == 5 && mode == "--qualify"),
              "Usage: product-grant-test [--compare assets before after product | --qualify assets career new-directory]");
        const fs::path assets = argv[2];
        std::istringstream input(text(assets / "combat-catalog.txt"));
        const auto catalog = content::read_combat_catalog(input);
        const auto load = [&](const fs::path &path) {
            return persistence::decode_career_save(tools::read_file(path), text(assets / "content-id.txt"),
                text(assets / "profile-content-id.txt"), catalog.definitions).state;
        };
        if (mode == "--qualify") {
            auto career = load(argv[3]);
            check(career.battle.has_value(), "Active battle fixture required to verify headquarters ownership");
            const fs::path output = argv[4];
            check(!fs::exists(output), "Qualification output must be new");
            fs::create_directories(output);
            for (int product = 0; product < 8; ++product) {
                auto expected = career;
                expected_grant(expected, product);
                check(runtime::grant_product(career, product) && career == expected,
                      "Active-battle grant changed unrelated career state");
                const auto bytes = persistence::encode_career_save(career, product + 1, catalog.definitions);
                const auto decoded = persistence::decode_career_save(bytes, career.content_id,
                    career.profile_content_id, catalog.definitions).state;
                check(decoded == expected, "Active-battle grant did not survive full save roundtrip");
                std::ofstream file(output / ("product-" + std::to_string(product) + ".ew4save"), std::ios::binary);
                file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
                check(bool(file), "Cannot retain qualification state");
            }
            std::cout << "PASS: eight active-battle grants preserve complete career and both random streams; save roundtrips match\n";
            return 0;
        }
        auto expected = load(argv[3]);
        expected_grant(expected, std::stoi(argv[5]));
        check(expected == load(argv[4]), "Complete career differs after product grant");
        std::cout << "PASS: product grant matches complete career; only requested balance or capacity changed\n";
    } catch (const std::exception &failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
