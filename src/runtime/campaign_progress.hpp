#pragma once
#include <array>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <string>

namespace ew4::runtime {
struct CareerState;
struct GameState;
struct CampaignMissionProgress {
    bool unlocked = false;
    bool hidden = false;
    std::int32_t best_stars = 0;
    bool operator==(const CampaignMissionProgress &) const = default;
};
struct CampaignProgress {
    std::string content_id;
    std::array<std::array<CampaignMissionProgress, 20>, 8> lines{};
    std::array<bool, 8> completion_claimed{};
    bool operator==(const CampaignProgress &) const = default;
};
struct CampaignCompletionReward {
    std::int32_t medals = 0, badges = 0, refreshes = 0;
    bool operator==(const CampaignCompletionReward &) const = default;
};
struct CampaignResult {
    std::int32_t round = 0, stars = 0, previous_best = 0, awarded_medals = 0;
    std::optional<CampaignCompletionReward> completion{};
    bool operator==(const CampaignResult &) const = default;
};
struct CampaignScenario {
    int line = 0, mission = 0;
    bool originally_hidden = false, alternate = false, branch = false;
    int round_limit = 0, five_star_round = 0;
    std::string country{};
};
struct CampaignCatalog {
    std::string content_id;
    std::map<std::string, CampaignScenario> scenarios;
    const CampaignScenario *primary(int line, int mission) const;
};
CampaignCatalog read_campaign_catalog(std::istream &input, std::string content_id);
// Attaches new progress to a pre-progress career without changing its bank,
// current battle or commanders. Existing content must match exactly.
bool initialize_campaign_progress(CareerState &career, const CampaignCatalog &catalog);
bool campaign_line_unlocked(const CampaignProgress &progress, const CampaignCatalog &catalog, int line);
bool campaign_available(const CareerState &career, const CampaignCatalog &catalog, const std::string &file);
void start_campaign_battle(CareerState &career, GameState next, std::string slot, const CampaignCatalog &catalog,
                           const std::string &file);
int campaign_stars(int round, int round_limit, int five_star_round);
// Settles only a tracked career campaign terminal state. The caller commits
// battle, progress, receipt and headquarters together; repeat calls are no-ops.
bool settle_campaign_battle(CareerState &career, const CampaignCatalog &catalog);
bool campaign_completion_available(const CareerState &career, const CampaignCatalog &catalog);
// Enter the final campaign screen after acknowledging the single battle result.
// The caller saves the reward receipt and claimed flag with the updated bank.
bool complete_campaign_line(CareerState &career, const CampaignCatalog &catalog);
} // namespace ew4::runtime
