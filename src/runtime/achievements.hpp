#pragma once
#include <cstdint>

namespace ew4::runtime {
struct CareerState;
struct CampaignCatalog;
struct AchievementSummary {
    std::int32_t earned_stars = 0, available_stars = 0;
    std::int32_t military_level = 1, military_score = 0;
    std::int32_t nobility_level = 1, nobility_score = 0;
    bool operator==(const AchievementSummary &) const = default;
};
// Derived from the authoritative career. Opening the achievement page never
// mutates currency, commander XP, campaign progress, conquest records or RNG.
AchievementSummary career_achievements(const CareerState &, const CampaignCatalog &);
} // namespace ew4::runtime
