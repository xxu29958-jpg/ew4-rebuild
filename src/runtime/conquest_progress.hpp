#pragma once
#include <array>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ew4::rules {
struct CombatDefinitions;
}
namespace ew4::runtime {
struct CareerState;
struct GameState;
struct ConquestScenario {
    int index = 0, continent = 0;
};
struct PrincessDefinition {
    int commander = 0, continent = 0, threshold = 0;
};
struct ConquestCatalog {
    std::string content_id;
    std::map<std::string, ConquestScenario> scenarios;
    std::array<PrincessDefinition, 8> princesses{};
};
struct ConquestProgress {
    std::string content_id;
    std::array<std::int32_t, 3> best_scores{};
    std::array<std::vector<std::string>, 6> completed_countries{};
    std::array<bool, 8> princess_unlocked{}, princess_claimed{};
    bool operator==(const ConquestProgress &) const = default;
};
struct ConquestResult {
    std::int32_t round = 0, source_continent = 0, normal_score = 0, asia_score = 0;
    // -1 awaits the original Asia/continent choice; otherwise 0/1/2 is final.
    std::int32_t selected_continent = -1, unlocked_princess = -1;
    bool operator==(const ConquestResult &) const = default;
};
ConquestCatalog read_conquest_catalog(std::istream &input, std::string content_id);
// Existing ongoing conquest sessions have an exact filename-prefixed slot.
// Attach only those; never retroactively reward an untracked terminal session.
bool initialize_conquest_progress(CareerState &, const ConquestCatalog &);
void start_conquest_battle(CareerState &, GameState, std::string slot, const ConquestCatalog &,
                           const std::string &file);
int conquest_score(const CareerState &, int continent, bool asia);
bool conquest_asia_available(int round, int continent);
// Profile update used by the once-only result transaction; returns one unlock.
int record_conquest_score(ConquestProgress &, const ConquestCatalog &, int continent, int score);
void record_conquest_country(ConquestProgress &, int scenario, const std::string &country);
bool settle_conquest_battle(CareerState &, const ConquestCatalog &);
bool choose_conquest_result(CareerState &, const ConquestCatalog &, bool asia);
bool can_claim_princess(const CareerState &, const ConquestCatalog &, int id);
bool claim_princess(CareerState &, const rules::CombatDefinitions &, const ConquestCatalog &, int id);
} // namespace ew4::runtime
