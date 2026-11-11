#include "runtime/campaign_progress.hpp"
#include "runtime/career_state.hpp"
#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>

namespace ew4::runtime {
const CampaignScenario *CampaignCatalog::primary(int line, int mission) const {
    for (const auto &[file, entry] : scenarios) {
        (void)file;
        if (entry.line == line && entry.mission == mission && !entry.alternate)
            return &entry;
    }
    return nullptr;
}
CampaignCatalog read_campaign_catalog(std::istream &input, std::string content_id) {
    CampaignCatalog result{std::move(content_id), {}};
    std::string magic, file;
    int version = 0, count = 0;
    if (!(input >> magic >> version >> count) || magic != "EW4-CAMPAIGNS" || version != 1 || count < 1 ||
        count > 320 || result.content_id.empty())
        throw std::runtime_error("Invalid campaign catalog header");
    for (int i = 0; i < count; ++i) {
        CampaignScenario entry;
        if (!(input >> file >> entry.line >> entry.mission >> entry.originally_hidden >> entry.alternate >>
              entry.branch >> entry.round_limit >> entry.five_star_round >> entry.country) ||
            entry.line < 0 || entry.line >= 6 || entry.mission < 0 || entry.mission >= 20 ||
            entry.five_star_round < 1 || entry.round_limit <= entry.five_star_round ||
            !result.scenarios.emplace(file, entry).second)
            throw std::runtime_error("Invalid campaign catalog entry");
    }
    if (input >> magic)
        throw std::runtime_error("Trailing campaign catalog data");
    for (const auto &[name, entry] : result.scenarios) {
        (void)name;
        for (int mission = 0; mission <= entry.mission; ++mission)
            if (!result.primary(entry.line, mission))
                throw std::runtime_error("Non-contiguous campaign definition");
    }
    return result;
}
bool initialize_campaign_progress(CareerState &career, const CampaignCatalog &catalog) {
    if (career.campaign) {
        if (career.campaign->content_id != catalog.content_id)
            throw std::runtime_error("Campaign progress content changed");
        return false;
    }
    CampaignProgress progress;
    progress.content_id = catalog.content_id;
    for (auto &line : progress.lines)
        line[0].unlocked = true;
    for (const auto &[file, entry] : catalog.scenarios) {
        (void)file;
        progress.lines[entry.line][entry.mission].hidden = entry.originally_hidden;
    }
    career.campaign = std::move(progress);
    return true;
}
namespace {
int final_mission(const CampaignCatalog &catalog, int line) {
    int last = -1;
    for (int mission = 0; mission < 20; ++mission) {
        const auto *entry = catalog.primary(line, mission);
        if (!entry)
            break;
        if (!entry->originally_hidden)
            last = mission;
    }
    return last;
}
bool completed(const CampaignProgress &progress, const CampaignCatalog &catalog, int line) {
    const int last = final_mission(catalog, line);
    return last >= 0 && progress.lines.at(line)[last].best_stars > 0;
}
void require_catalog(const CareerState &career, const CampaignCatalog &catalog) {
    if (!career.campaign || career.campaign->content_id != catalog.content_id)
        throw std::invalid_argument("Campaign progress/catalog mismatch");
}
} // namespace
bool campaign_line_unlocked(const CampaignProgress &progress, const CampaignCatalog &catalog, int line) {
    if (line < 0 || line >= 6 || !catalog.primary(line, 0))
        return false;
    if (line < 2)
        return true;
    if (line == 2)
        return completed(progress, catalog, 0) || completed(progress, catalog, 1);
    return completed(progress, catalog, line - 1);
}
bool campaign_available(const CareerState &career, const CampaignCatalog &catalog, const std::string &file) {
    require_catalog(career, catalog);
    const auto found = catalog.scenarios.find(file);
    if (found == catalog.scenarios.end())
        return false;
    const auto &entry = found->second;
    const auto &progress = career.campaign->lines[entry.line][entry.mission];
    return campaign_line_unlocked(*career.campaign, catalog, entry.line) && progress.unlocked && !progress.hidden;
}
void start_campaign_battle(CareerState &career, GameState next, std::string slot, const CampaignCatalog &catalog,
                           const std::string &file) {
    if (!campaign_available(career, catalog, file))
        throw std::invalid_argument("战役尚未解锁");
    if (next.battle.game_mode != 1 || next.battle.round_limit != catalog.scenarios.at(file).round_limit)
        throw std::invalid_argument("Campaign battle data mismatch");
    start_career_battle(career, std::move(next), std::move(slot));
    career.active_campaign_file = file;
}
int campaign_stars(int round, int round_limit, int five_star_round) {
    if (round < 1 || five_star_round < 1 || round_limit <= five_star_round)
        throw std::invalid_argument("Invalid campaign rating input");
    if (round <= five_star_round)
        return 5;
    if (round >= round_limit)
        return 1;
    return std::max(
        2, static_cast<int>((std::int64_t{round_limit - round} * 4) / (round_limit - five_star_round) + 1));
}
bool settle_campaign_battle(CareerState &career, const CampaignCatalog &catalog) {
    if (career.active_campaign_file.empty() || !career.battle || !career.battle->battle.player_won ||
        career.campaign_result)
        return false;
    require_catalog(career, catalog);
    const auto &entry = catalog.scenarios.at(career.active_campaign_file);
    const auto &battle = *career.battle;
    if (battle.battle.game_mode != 1 || battle.battle.round_limit != entry.round_limit)
        throw std::invalid_argument("Campaign settlement battle mismatch");
    auto progress = *career.campaign;
    auto &line = progress.lines[entry.line];
    CampaignResult result{battle.battle.round, 0, line[entry.mission].best_stars, 0};
    if (*battle.battle.player_won) {
        result.stars = campaign_stars(battle.battle.round, entry.round_limit, entry.five_star_round);
        for (int next = entry.mission + 1; next < 20; ++next) {
            line[next].unlocked = true;
            if (!line[next].hidden)
                break;
        }
        int optional_remaining = 0;
        std::string human_country;
        for (const auto &[id, country] : battle.position.countries) {
            (void)id;
            if (!country.ai_controlled) {
                if (human_country.empty())
                    human_country = country.name;
                continue;
            }
            for (int tile_id : country.territory_order) {
                const auto &tile = battle.position.tiles.at(tile_id);
                optional_remaining += tile.objective == 2;
                optional_remaining += tile.unit && tile.unit->objective == 2;
            }
        }
        if (optional_remaining == 0) {
            if (!entry.branch && entry.mission < 19)
                line[entry.mission + 1].hidden = false;
            else if (entry.branch && !human_country.empty())
                for (int next = entry.mission + 1; next <= entry.mission + 2 && next < 20; ++next) {
                    const auto *definition = catalog.primary(entry.line, next);
                    if (definition && definition->country == human_country) {
                        line[next].hidden = false;
                        break;
                    }
                }
        }
        constexpr std::array<int, 6> medals{0, 0, 5, 15, 25, 50};
        result.awarded_medals = std::max(0, medals.at(result.stars) - medals.at(result.previous_best));
        if (result.stars > result.previous_best) {
            line[entry.mission].best_stars = result.stars;
            career.inventory.slots[0].quantity =
                std::min(999, career.inventory.slots[0].quantity + result.stars - result.previous_best);
        }
    }
    auto &hq = headquarters(career);
    if (hq.medals > std::numeric_limits<std::int32_t>::max() - result.awarded_medals)
        throw std::overflow_error("Campaign reward exceeds medal capacity");
    hq.medals += result.awarded_medals;
    career.campaign = std::move(progress);
    career.campaign_result = result;
    return true;
}
bool campaign_completion_available(const CareerState &career, const CampaignCatalog &catalog) {
    if (!career.campaign_result || career.campaign_result->stars == 0 || career.active_campaign_file.empty())
        return false;
    require_catalog(career, catalog);
    const auto &entry = catalog.scenarios.at(career.active_campaign_file);
    return entry.mission == final_mission(catalog, entry.line);
}
bool complete_campaign_line(CareerState &career, const CampaignCatalog &catalog) {
    if (!campaign_completion_available(career, catalog) || career.campaign_result->completion)
        return false;
    // SceneComplete's six campaign rows, separately from single-battle rewards.
    constexpr std::array<CampaignCompletionReward, 6> rewards{{
        {0,1,1}, {50,0,1}, {50,0,1}, {0,1,1}, {50,0,1}, {0,1,1}}};
    const int line = catalog.scenarios.at(career.active_campaign_file).line;
    auto &claimed = career.campaign->completion_claimed.at(line);
    CampaignCompletionReward award;
    if (!claimed) {
        award = rewards.at(line);
        auto &hq = headquarters(career);
        const auto add_bank = [](std::int32_t value, std::int32_t amount) {
            return std::max(0, std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(value) +
                                                         static_cast<std::uint32_t>(amount)));
        };
        hq.medals = add_bank(hq.medals, award.medals);
        career.badges = add_bank(career.badges, award.badges);
        hq.refresh_progress = std::min(450, hq.refresh_progress + award.refreshes * 150);
        claimed = true;
    }
    career.campaign_result->completion = award;
    return true;
}
} // namespace ew4::runtime
