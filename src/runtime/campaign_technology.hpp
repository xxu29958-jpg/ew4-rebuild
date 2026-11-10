#pragma once
#include "rules/combat_inputs.hpp"
#include <array>
#include <istream>
#include <optional>
namespace ew4::runtime {
struct CareerState;
struct CampaignCatalog;
struct GameState;
using CampaignTechnologyLevels = std::array<std::int32_t, 26>;
struct CampaignTechnologyState {
    std::string content_id;
    std::array<CampaignTechnologyLevels, 6> levels{};
    bool operator==(const CampaignTechnologyState &) const = default;
};
struct CampaignTechnologyCatalog {
    std::string content_id;
    std::array<CampaignTechnologyLevels, 6> initial{};
    std::array<std::array<int, 4>, 26> prices{};
};
CampaignTechnologyCatalog read_campaign_technology(std::istream &, std::string content_id);
bool initialize_campaign_technology(CareerState &, const CampaignTechnologyCatalog &);
std::optional<int> campaign_technology_price(const CampaignTechnologyCatalog &, int type, int level);
bool upgrade_campaign_technology(CareerState &, const CampaignCatalog &, const CampaignTechnologyCatalog &,
                                 int line, int type);
// Original battle loader overwrites only the first human country's 26 technology words.
// Existing units, bank/resources and RNG are unaffected.
bool apply_campaign_technology(GameState &, const CampaignTechnologyLevels &);
bool synchronize_campaign_technology(CareerState &, const CampaignCatalog &);
void validate_campaign_technology(const CareerState &);
} // namespace ew4::runtime
