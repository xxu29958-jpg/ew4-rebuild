#include "runtime/career_state.hpp"
#include "rules/attack_targets.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/morale.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace ew4::runtime {
RecruitmentCatalog read_recruitment_catalog(std::istream &input) {
    RecruitmentCatalog result;
    std::string magic;
    int version = 0, count = 0;
    if (!(input >> magic >> version >> count) || magic != "EW4-RECRUITMENT" || version != 1 || count < 1 ||
        count > 1000)
        throw std::runtime_error("Invalid recruitment catalog header");
    for (int i = 0; i < count; ++i) {
        int id, price;
        if (!(input >> id >> price) || id <= 0 || price <= 0 || !result.medal_prices.emplace(id, price).second)
            throw std::runtime_error("Invalid recruitment catalog entry");
    }
    if (input >> magic)
        throw std::runtime_error("Trailing recruitment catalog data");
    return result;
}
CareerState new_career(std::string content_id, std::string profile_content_id) {
    CareerState state;
    state.content_id = std::move(content_id);
    state.profile_content_id = std::move(profile_content_id);
    state.idle_headquarters.medals = 350;
    state.idle_headquarters.refresh_progress = 300;
    return state;
}
rules::HeadquartersState &headquarters(CareerState &career) {
    return career.battle ? career.battle->headquarters : career.idle_headquarters;
}
const rules::HeadquartersState &headquarters(const CareerState &career) {
    return career.battle ? career.battle->headquarters : career.idle_headquarters;
}
bool recruit_commander(CareerState &career, const rules::CombatDefinitions &definitions,
                       const RecruitmentCatalog &catalog, int id) {
    const auto price = catalog.medal_prices.find(id);
    const auto &hq = headquarters(career);
    if (price == catalog.medal_prices.end() || price->second <= 0 || hq.medals < price->second ||
        rules::owns_commander(hq, id) || career.unlocked_commander_slots < 0 ||
        career.unlocked_commander_slots > 12 ||
        hq.commander_roster.size() >= static_cast<std::size_t>(career.unlocked_commander_slots))
        return false;
    auto next = hq;
    auto commander = rules::make_headquarters_commander(definitions, id);
    if (!next.reserve_commanders.emplace(id, std::move(commander)).second)
        throw std::runtime_error("Unregistered commander in reserve");
    next.commander_roster.push_back(id);
    next.medals -= price->second;
    headquarters(career) = std::move(next);
    return true;
}
void start_career_battle(CareerState &career, GameState next, std::string slot) {
    if (career.conquest_result && career.conquest_result->selected_continent == -1)
        throw std::invalid_argument("请先完成征服结算选择");
    if (next.content_id != career.content_id || next.headquarters != rules::HeadquartersState{} || slot.empty())
        throw std::invalid_argument("New battle does not match an empty career battle");
    auto carried = headquarters(career);
    if (career.battle) {
        rules::validate_commander_ownership(career.battle->position, carried);
        for (const auto &tile : career.battle->position.tiles)
            if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned) {
                const auto &commander = *tile.unit->commander;
                if (!carried.reserve_commanders.emplace(commander.definition_id, commander).second)
                    throw std::invalid_argument("Duplicate deployed career commander");
            }
    }
    if (!career.inventory.content_id.empty())
        next.platform_random.restore(career.battle ? career.battle->platform_random.state()
                                                   : career.inventory.idle_random);
    career.inventory.idle_random = rules::PlatformRandom{}.state();
    next.headquarters = std::move(carried);
    rules::validate_commander_ownership(next.position, next.headquarters);
    career.battle = std::move(next);
    career.idle_headquarters = {};
    career.battle_slot = std::move(slot);
    career.active_campaign_file.clear();
    career.campaign_result.reset();
    career.active_conquest_file.clear();
    career.conquest_result.reset();
}
CommanderTarget editable_commander(CareerState &c, int id) {
    if (!rules::owns_commander(headquarters(c), id))
        return {};
    auto &reserve = headquarters(c).reserve_commanders;
    if (auto it = reserve.find(id); it != reserve.end())
        return {&it->second, nullptr};
    if (c.battle) {
        auto &s = *c.battle;
        if (s.battle.player_won || s.turn.prompt != rules::TurnPrompt::none || s.ai.submitted ||
            s.position.countries.at(s.turn.current_country).ai_controlled)
            return {};
        for (auto &tile : s.position.tiles)
            if (tile.country == s.turn.current_country && tile.unit && tile.unit->commander &&
                tile.unit->commander->headquarters_owned && tile.unit->commander->definition_id == id)
                return {&*tile.unit->commander, &*tile.unit};
    }
    return {};
}
bool promote_commander(CareerState &career, int id, rules::CommanderPromotion promotion) {
    const auto target = editable_commander(career, id);
    if (!target.commander || rules::commander_promotion_cost(*target.commander, promotion) <= 0)
        return false;
    return rules::purchase_commander_promotion(*target.commander, headquarters(career).medals, promotion);
}
std::optional<rules::CommanderSnapshot>
preview_regroup(const CareerState &career, const rules::CombatDefinitions &definitions, int recipient, int donor) {
    const auto &hq = headquarters(career);
    if (recipient == donor || !rules::owns_commander(hq, recipient) || !rules::owns_commander(hq, donor))
        return std::nullopt;
    const auto locate = [&](int id) -> const rules::CommanderSnapshot * {
        if (const auto found = hq.reserve_commanders.find(id); found != hq.reserve_commanders.end())
            return &found->second;
        if (career.battle)
            for (const auto &tile : career.battle->position.tiles)
                if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned &&
                    tile.unit->commander->definition_id == id)
                    return &*tile.unit->commander;
        return nullptr;
    };
    const auto *target = locate(recipient);
    const auto *consumed = locate(donor);
    if (!target || !consumed || !target->headquarters_owned || !consumed->headquarters_owned)
        return std::nullopt;
    return rules::regrouped_commander(*target, *consumed, definitions);
}
bool regroup_commander(CareerState &career, const rules::CombatDefinitions &definitions, int recipient,
                       int donor) {
    const auto result = preview_regroup(career, definitions, recipient, donor);
    if (!result)
        return false;
    auto &hq = headquarters(career);
    if (auto target = hq.reserve_commanders.find(recipient); target != hq.reserve_commanders.end())
        target->second = *result;
    if (career.battle) {
        auto &position = career.battle->position;
        std::set<int> changed_countries;
        for (auto &tile : position.tiles) {
            if (!tile.unit || !tile.unit->commander || !tile.unit->commander->headquarters_owned)
                continue;
            const int id = tile.unit->commander->definition_id;
            if (id != recipient && id != donor)
                continue;
            rules::rebind_headquarters_commander(*tile.unit, definitions, id == recipient ? result : std::nullopt);
            const int country = tile.country.value();
            rules::recalculate_morale(*tile.unit, definitions, position.countries.at(country));
            changed_countries.insert(country);
        }
        for (int country : changed_countries)
            rules::refresh_country_attack_cache(position, definitions, country);
    }
    hq.reserve_commanders.erase(donor); // Equipped donor items disappear with it.
    std::erase(hq.commander_roster, donor);
    return true;
}
bool can_deploy_commander(const CareerState &career, int tile, int id) {
    if (!career.battle)
        return false;
    const auto &s = *career.battle;
    if (tile < 0 || tile >= static_cast<int>(s.position.tiles.size()) || s.battle.player_won ||
        s.turn.prompt != rules::TurnPrompt::none || s.ai.submitted)
        return false;
    const auto &target = s.position.tiles[tile];
    const auto &country = s.position.countries.at(s.turn.current_country);
    if (!target.active || !target.unit || target.country != s.turn.current_country || country.ai_controlled)
        return false;
    return !target.unit->commander && rules::owns_commander(s.headquarters, id) &&
           s.headquarters.reserve_commanders.contains(id);
}
bool deploy_commander(CareerState &career, const rules::CombatDefinitions &definitions, int tile, int id) {
    if (!can_deploy_commander(career, tile, id))
        return false;
    auto &s = *career.battle;
    auto &target = s.position.tiles[tile];
    if (!rules::attach_headquarters_commander(*target.unit, definitions, s.headquarters, id))
        return false;
    rules::refresh_country_attack_cache(s.position, definitions, s.turn.current_country);
    return true;
}
} // namespace ew4::runtime
