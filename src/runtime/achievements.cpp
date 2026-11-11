#include "runtime/achievements.hpp"
#include "runtime/career_state.hpp"
#include <bit>
#include <stdexcept>

namespace ew4::runtime {
namespace {
int profile_level(int total, int first, int threshold, float multiplier) {
    if (total < first)
        return 1;
    int level = 2;
    while (level < 99 && total >= threshold) {
        ++level;
        const float next = static_cast<float>(threshold) * multiplier;
        // Match the original cvttss2si conversion at the final large levels.
        threshold = next >= 2147483648.0f || next < -2147483648.0f ? INT32_MIN : static_cast<int>(next);
    }
    return level;
}
} // namespace

AchievementSummary career_achievements(const CareerState &career, const CampaignCatalog &catalog) {
    if (!career.campaign || career.campaign->content_id != catalog.content_id)
        throw std::invalid_argument("Achievement campaign progress unavailable");
    AchievementSummary result;
    for (const auto &line : career.campaign->lines)
        for (const auto &mission : line)
            result.earned_stars += mission.best_stars;
    // Count original named missions, stopping at the first absent entry in
    // each line. Alternate country files do not provide extra stars.
    for (int line = 0; line < 8; ++line)
        for (int mission = 0; mission < 20 && catalog.primary(line, mission); ++mission)
            result.available_stars += 5;

    const auto &hq = headquarters(career);
    const rules::CombatSnapshot empty{};
    rules::validate_commander_ownership(career.battle ? career.battle->position : empty, hq);
    std::uint32_t rank_total = 0, noble_total = 0;
    const auto add = [&](const rules::CommanderSnapshot &commander) {
        const auto experience = rules::commander_lifetime_experience(commander);
        rank_total += static_cast<std::uint32_t>(experience.rank);
        noble_total += static_cast<std::uint32_t>(experience.nobility);
    };
    for (const auto &[id, commander] : hq.reserve_commanders) {
        (void)id;
        add(commander);
    }
    if (career.battle)
        for (const auto &tile : career.battle->position.tiles)
            if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned)
                add(*tile.unit->commander);
    const int military = std::bit_cast<std::int32_t>(rank_total);
    const int nobility = std::bit_cast<std::int32_t>(noble_total);
    result.military_level = profile_level(military, 100, 121, 1.214f);
    result.military_score = military / 10;
    result.nobility_level = profile_level(nobility, 50, 56, 1.125f);
    result.nobility_score = std::bit_cast<std::int32_t>(noble_total * 4u);
    return result;
}
} // namespace ew4::runtime
