#include "runtime/conquest_progress.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/career_state.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace ew4::runtime {
ConquestCatalog read_conquest_catalog(std::istream &input, std::string content_id) {
    ConquestCatalog result{std::move(content_id), {}, {}};
    std::string magic, file;
    int version = 0, count = 0;
    if (!(input >> magic >> version >> count) || magic != "EW4-CONQUESTS" || version != 1 || count != 6 ||
        result.content_id.empty())
        throw std::runtime_error("Invalid conquest catalog header");
    std::set<int> indices;
    for (int i = 0; i < count; ++i) {
        ConquestScenario entry;
        if (!(input >> file >> entry.index >> entry.continent) || entry.index < 0 || entry.index >= 6 ||
            entry.continent < 0 || entry.continent > 1 || !indices.insert(entry.index).second ||
            !result.scenarios.emplace(file, entry).second)
            throw std::runtime_error("Invalid conquest catalog scenario");
    }
    std::set<int> commanders;
    for (int i = 0; i < 8; ++i) {
        int id;
        auto &entry = result.princesses[i];
        if (!(input >> id >> entry.commander >> entry.continent >> entry.threshold) || id != i ||
            entry.commander <= 0 || entry.continent < 0 || entry.continent > 2 || entry.threshold < 0 ||
            entry.threshold >= 1000 || !commanders.insert(entry.commander).second)
            throw std::runtime_error("Invalid conquest princess definition");
    }
    if (input >> magic)
        throw std::runtime_error("Trailing conquest catalog data");
    return result;
}
namespace {
void require_catalog(const CareerState &career, const ConquestCatalog &catalog) {
    if (!career.conquest || career.conquest->content_id != catalog.content_id)
        throw std::invalid_argument("Conquest progress/catalog mismatch");
}
const rules::CommanderSnapshot &commander(const CareerState &career, int id) {
    const auto &hq = headquarters(career);
    auto found = hq.reserve_commanders.find(id);
    if (found != hq.reserve_commanders.end())
        return found->second;
    if (career.battle)
        for (const auto &tile : career.battle->position.tiles)
            if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned &&
                tile.unit->commander->definition_id == id)
                return *tile.unit->commander;
    throw std::invalid_argument("Missing owned commander for conquest score");
}
} // namespace
bool initialize_conquest_progress(CareerState &career, const ConquestCatalog &catalog) {
    if (career.conquest) {
        require_catalog(career, catalog);
        return false;
    }
    career.conquest.emplace();
    career.conquest->content_id = catalog.content_id;
    if (career.battle && career.battle->battle.game_mode == 2 && !career.battle->battle.player_won)
        for (const auto &[file, entry] : catalog.scenarios) {
            (void)entry;
            if (career.battle_slot.starts_with(file + "-")) {
                career.active_conquest_file = file;
                break;
            }
        }
    return true;
}
void start_conquest_battle(CareerState &career, GameState next, std::string slot, const ConquestCatalog &catalog,
                           const std::string &file) {
    require_catalog(career, catalog);
    if (!catalog.scenarios.contains(file) || next.battle.game_mode != 2)
        throw std::invalid_argument("Conquest battle data mismatch");
    start_career_battle(career, std::move(next), std::move(slot));
    career.active_conquest_file = file;
}
bool conquest_asia_available(int round, int continent) {
    return round >= 1 && (continent == 0 || continent == 1) && round <= (continent == 0 ? 65 : 55);
}
int conquest_score(const CareerState &career, int continent, bool asia) {
    if (!career.battle || continent < 0 || continent > 1 || career.battle->battle.round < 1)
        throw std::invalid_argument("Invalid conquest score inputs");
    const int round = career.battle->battle.round;
    std::int64_t headquarters_term = 0, campaign_stars = 0, resources = 0;
    for (int id : headquarters(career).commander_roster) {
        const auto &c = commander(career, id);
        headquarters_term += std::int64_t{10} * (c.rank + 2) * (c.rank + 1) +
                             std::int64_t{25} * (c.nobility_rank + 2) * (c.nobility_rank + 1);
    }
    if (career.campaign)
        for (const auto &line : career.campaign->lines)
            for (const auto &mission : line)
                campaign_stars += mission.best_stars;
    for (const auto &[id, country] : career.battle->position.countries) {
        (void)id;
        if (!country.ai_controlled) {
            resources = (std::int64_t{2} * country.resources.money + std::int64_t{4} * country.resources.industry +
                         country.resources.food) /
                        10;
            break;
        }
    }
    int round_term = 0;
    if (!asia) {
        if (round <= 31)
            round_term = 23330;
        else if (round < 100) {
            const int step = round < 46 ? 4 : round <= 55 ? 3 : round <= 65 ? 2 : round <= 75 ? 1 : 0;
            round_term = static_cast<int>(float((100 - round) * 111) * (1.0f + 0.5f * step));
        }
    } else {
        if (round <= 20)
            round_term = 21000;
        else if (round < 100) {
            const int step = continent == 0 ? (round <= 30   ? 4
                                               : round <= 40 ? 3
                                               : round <= 50 ? 2
                                               : round <= 60 ? 1
                                                             : 0)
                                            : (round <= 25   ? 4
                                               : round <= 35 ? 3
                                               : round <= 45 ? 2
                                               : round <= 50 ? 1
                                                             : 0);
            round_term = static_cast<int>(float((100 - round) * 130) * (0.5f * step));
        }
    }
    const auto total = resources + round_term + std::min<std::int64_t>(headquarters_term, asia ? 17500 : 6999) +
                       std::min<std::int64_t>(campaign_stars * (asia ? 17 : 10), asia ? 7000 : 2333);
    const auto percent =
        asia ? std::min<std::int64_t>(100, total / 700) : std::clamp<std::int64_t>(total * 100 / 46660, 1, 100);
    constexpr std::array<int, 20> normal{91, 87, 83, 79, 75, 71, 67, 63, 59, 55,
                                         51, 47, 43, 39, 35, 31, 27, 23, 16, 1};
    constexpr std::array<int, 20> challenge{95, 91, 87, 83, 79, 75, 71, 67, 63, 59,
                                            55, 51, 47, 43, 39, 35, 31, 27, 23, 16};
    const auto &thresholds = asia ? challenge : normal;
    for (int i = 0; i < 20; ++i)
        if (percent >= thresholds[i])
            return 1000 - i * 50;
    return asia ? 10 : 0;
}
int record_conquest_score(ConquestProgress &progress, const ConquestCatalog &catalog, int continent, int score) {
    if (progress.content_id != catalog.content_id || continent < 0 || continent > 2 || score < 0 || score > 1000)
        throw std::invalid_argument("Invalid conquest score record");
    progress.best_scores[continent] = std::max(progress.best_scores[continent], score);
    int chosen = -1;
    for (int i = 0; i < 8; ++i) {
        const auto &p = catalog.princesses[i];
        if (!progress.princess_unlocked[i] && p.continent == continent && score > p.threshold &&
            (chosen < 0 || p.threshold < catalog.princesses[chosen].threshold))
            chosen = i;
    }
    if (chosen >= 0)
        progress.princess_unlocked[chosen] = true;
    return chosen;
}
void record_conquest_country(ConquestProgress &progress, int scenario, const std::string &country) {
    if (country.empty() || country.size() > 7)
        throw std::invalid_argument("Invalid completed country code");
    auto &countries = progress.completed_countries.at(scenario);
    if (countries.size() < 7 && std::find(countries.begin(), countries.end(), country) == countries.end())
        countries.push_back(country);
}
bool settle_conquest_battle(CareerState &career, const ConquestCatalog &catalog) {
    if (career.active_conquest_file.empty() || !career.battle || !career.battle->battle.player_won ||
        career.conquest_result)
        return false;
    require_catalog(career, catalog);
    const auto &entry = catalog.scenarios.at(career.active_conquest_file);
    const auto &battle = *career.battle;
    if (battle.battle.game_mode != 2)
        throw std::invalid_argument("Conquest settlement battle mismatch");
    ConquestResult result;
    result.round = battle.battle.round;
    result.source_continent = entry.continent;
    if (*battle.battle.player_won) {
        result.normal_score = conquest_score(career, entry.continent, false);
        if (conquest_asia_available(result.round, entry.continent))
            result.asia_score = conquest_score(career, entry.continent, true);
        for (const auto &[id, country] : battle.position.countries) {
            (void)id;
            if (!country.ai_controlled) {
                record_conquest_country(*career.conquest, entry.index, country.name);
                break;
            }
        }
    }
    if (!result.asia_score) {
        result.selected_continent = entry.continent;
        if (*battle.battle.player_won)
            result.unlocked_princess =
                record_conquest_score(*career.conquest, catalog, entry.continent, result.normal_score);
    }
    career.conquest_result = result;
    return true;
}
bool choose_conquest_result(CareerState &career, const ConquestCatalog &catalog, bool asia) {
    require_catalog(career, catalog);
    if (!career.conquest_result || career.conquest_result->selected_continent != -1)
        return false;
    auto &result = *career.conquest_result;
    if (!career.battle || !career.battle->battle.player_won.value_or(false) || !result.asia_score)
        throw std::invalid_argument("Invalid pending conquest choice");
    result.selected_continent = asia ? 2 : result.source_continent;
    result.unlocked_princess = record_conquest_score(*career.conquest, catalog, result.selected_continent,
                                                     asia ? result.asia_score : result.normal_score);
    return true;
}
bool can_claim_princess(const CareerState &career, const ConquestCatalog &catalog, int id) {
    require_catalog(career, catalog);
    if (id < 0 || id >= 8 || !career.conquest->princess_unlocked[id] || career.conquest->princess_claimed[id])
        return false;
    const auto &hq = headquarters(career);
    const int commander_id = catalog.princesses[id].commander;
    return hq.commander_roster.size() < static_cast<std::size_t>(career.unlocked_commander_slots) &&
           !rules::owns_commander(hq, commander_id);
}
bool claim_princess(CareerState &career, const rules::CombatDefinitions &definitions,
                    const ConquestCatalog &catalog, int id) {
    if (!can_claim_princess(career, catalog, id))
        return false;
    auto &hq = headquarters(career);
    const int commander_id = catalog.princesses[id].commander;
    auto next = hq;
    next.reserve_commanders.emplace(commander_id, rules::make_headquarters_commander(definitions, commander_id));
    next.commander_roster.push_back(commander_id);
    hq = std::move(next);
    career.conquest->princess_claimed[id] = true;
    return true;
}
} // namespace ew4::runtime
