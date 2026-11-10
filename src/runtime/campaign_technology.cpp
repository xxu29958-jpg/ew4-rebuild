#include "runtime/campaign_technology.hpp"
#include "runtime/career_state.hpp"
#include <algorithm>
#include <stdexcept>
namespace ew4::runtime {
CampaignTechnologyCatalog read_campaign_technology(std::istream &in, std::string identity) {
    CampaignTechnologyCatalog result;
    result.content_id = std::move(identity);
    std::string tag;
    int version;
    if (!(in >> tag >> version) || tag != "EW4-TECHNOLOGY-CATALOG" || version != 1 || result.content_id.empty())
        throw std::runtime_error("Invalid campaign technology catalog");
    for (auto &line : result.initial)
        for (auto &level : line)
            if (!(in >> level) || level < -1 || level > 3)
                throw std::runtime_error("Invalid initial campaign technology");
    for (auto &row : result.prices)
        for (auto &price : row)
            if (!(in >> price) || price < 0 || price > 999)
                throw std::runtime_error("Invalid campaign technology price");
    if (in >> tag)
        throw std::runtime_error("Trailing campaign technology data");
    return result;
}
bool initialize_campaign_technology(CareerState &career, const CampaignTechnologyCatalog &catalog) {
    if (career.technology) {
        if (career.technology->content_id != catalog.content_id)
            throw std::runtime_error("Campaign technology content changed");
        return false;
    }
    career.technology = CampaignTechnologyState{catalog.content_id, catalog.initial};
    return true;
}
std::optional<int> campaign_technology_price(const CampaignTechnologyCatalog &catalog, int type, int level) {
    if (type < 0 || type >= 26 || level < -1 || level >= 3)
        return std::nullopt;
    return catalog.prices.at(type).at(level + 1);
}
bool upgrade_campaign_technology(CareerState &career, const CampaignCatalog &campaigns,
                                 const CampaignTechnologyCatalog &catalog, int line, int type) {
    if (!career.technology || career.technology->content_id != catalog.content_id || !career.campaign ||
        career.campaign->content_id != campaigns.content_id ||
        !campaign_line_unlocked(*career.campaign, campaigns, line) || type < 0 || type >= 26 ||
        career.inventory.content_id.empty())
        return false;
    auto &level = career.technology->levels.at(line).at(type);
    const auto cost = campaign_technology_price(catalog, type, level);
    auto &stars = career.inventory.slots[0].quantity;
    if (!cost || stars < *cost)
        return false;
    stars -= *cost;
    ++level;
    return true;
}
bool apply_campaign_technology(GameState &game, const CampaignTechnologyLevels &levels) {
    if (game.battle.game_mode != 1)
        throw std::invalid_argument("Campaign technology requires campaign mode");
    for (auto &[id, country] : game.position.countries) {
        (void)id;
        if (country.ai_controlled)
            continue;
        auto before = country;
        std::copy_n(levels.begin(), 22, country.army_technology.begin());
        country.income_technology = {levels[23], levels[24], levels[22]};
        country.transport_technology = levels[25];
        return before != country;
    }
    throw std::runtime_error("Campaign has no human country");
}
bool synchronize_campaign_technology(CareerState &career, const CampaignCatalog &campaigns) {
    if (!career.battle || career.active_campaign_file.empty() || !career.technology)
        return false;
    const int line = campaigns.scenarios.at(career.active_campaign_file).line;
    return apply_campaign_technology(*career.battle, career.technology->levels.at(line));
}
void validate_campaign_technology(const CareerState &career) {
    if (!career.technology)
        return;
    if (career.technology->content_id.empty())
        throw std::invalid_argument("Missing campaign technology identity");
    for (const auto &line : career.technology->levels)
        for (int level : line)
            if (level < -1 || level > 3)
                throw std::invalid_argument("Invalid saved campaign technology level");
}
} // namespace ew4::runtime
