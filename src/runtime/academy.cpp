#include "runtime/academy.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/career_state.hpp"
#include <set>
#include <stdexcept>

namespace ew4::runtime {
namespace {
void require_catalog(const CareerState &c, const AcademyCatalog &data) {
    if (!c.academy || data.content_id.empty() || c.academy->content_id != data.content_id)
        throw std::invalid_argument("Academy content mismatch");
}
void roll(CareerState &c, const AcademyCatalog &data, int group) {
    std::set<int> excluded;
    for (const auto &offers : c.academy->groups)
        for (const auto &offer : offers)
            if (offer.commander >= 0)
                excluded.insert(offer.commander);
    for (int id : headquarters(c).commander_roster)
        excluded.insert(id);
    rules::PlatformRandom idle;
    idle.restore(c.inventory.idle_random);
    auto &random = c.battle ? c.battle->platform_random : idle;
    std::array<AcademyOffer, 6> next{};
    for (int i = 0; i < 6 - 2 * group; ++i) {
        std::vector<int> candidates;
        for (const auto &[id, def] : data.commanders)
            if (def.stars >= 1 + group * 3 && def.stars <= 3 + group * 3 && !excluded.contains(id))
                candidates.push_back(id);
        if (candidates.empty())
            break;
        const int id = candidates[random.draw(static_cast<int>(candidates.size()))];
        const auto &def = data.commanders.at(id);
        next[i] = {id, def.medals, def.badges};
        excluded.insert(id);
    }
    c.academy->groups[group] = next;
    if (!c.battle)
        c.inventory.idle_random = idle.state();
}
} // namespace
AcademyCatalog read_academy_catalog(std::istream &in, std::string content_id) {
    AcademyCatalog result{std::move(content_id), {}};
    std::string magic;
    int version, count;
    if (!(in >> magic >> version >> count) || magic != "EW4-ACADEMY" || version != 1 || count < 1 || count > 300 ||
        result.content_id.empty())
        throw std::runtime_error("Invalid academy catalog header");
    for (int i = 0; i < count; ++i) {
        int id;
        AcademyDefinition d{};
        if (!(in >> id >> d.stars >> d.medals >> d.badges) || id <= 0 || d.stars < 1 || d.stars > 9 ||
            d.medals < 0 || d.medals > 1000000 || d.badges < 0 || d.badges > 1000000 ||
            !result.commanders.emplace(id, d).second)
            throw std::runtime_error("Invalid academy catalog entry");
    }
    if (in >> magic)
        throw std::runtime_error("Trailing academy catalog data");
    return result;
}
bool initialize_academy(CareerState &c, const AcademyCatalog &data) {
    if (c.academy) {
        require_catalog(c, data);
        for (int group = 0; group < 3; ++group)
            for (const auto &offer : c.academy->groups[group]) {
                if (offer.commander < 0)
                    continue;
                const auto it = data.commanders.find(offer.commander);
                if (it == data.commanders.end() || it->second.stars < 1 + group * 3 ||
                    it->second.stars > 3 + group * 3 || it->second.medals != offer.medals ||
                    it->second.badges != offer.badges)
                    throw std::invalid_argument("Saved academy offer differs from content");
            }
        return false;
    }
    if (data.content_id.empty() || c.inventory.content_id.empty())
        throw std::invalid_argument("Academy requires initialized profile inventory");
    c.academy = AcademyState{data.content_id, {}};
    for (int group = 0; group < 3; ++group)
        roll(c, data, group);
    return true;
}
void validate_academy(const CareerState &c, const rules::CombatDefinitions &defs) {
    if (!c.academy)
        return;
    if (c.academy->content_id.empty() || c.inventory.content_id.empty())
        throw std::invalid_argument("Invalid academy identity");
    std::set<int> seen;
    for (int group = 0; group < 3; ++group)
        for (int slot = 0; slot < 6; ++slot) {
            const auto &offer = c.academy->groups[group][slot];
            if (offer.commander < -1 || offer.medals < 0 || offer.medals > 1000000 || offer.badges < 0 ||
                offer.badges > 1000000 ||
                (slot >= 6 - 2 * group && offer != AcademyOffer{}) ||
                (offer.commander >= 0 && (!defs.commanders.contains(offer.commander) ||
                                         !seen.insert(offer.commander).second ||
                                         rules::owns_commander(headquarters(c), offer.commander))))
                throw std::invalid_argument("Invalid saved academy candidate");
        }
}
bool refresh_academy(CareerState &c, const AcademyCatalog &data, int group) {
    require_catalog(c, data);
    if (group < 0 || group >= 3 || headquarters(c).refresh_progress < 150)
        return false;
    roll(c, data, group);
    headquarters(c).refresh_progress -= 150;
    return true;
}
bool academy_purchase_available(const CareerState &c, const AcademyCatalog &data, int group, int slot,
                                int expected_commander, AcademyCurrency currency) {
    require_catalog(c, data);
    if (group < 0 || group >= 3 || slot < 0 || slot >= 6 - 2 * group || expected_commander < 0 ||
        (currency != AcademyCurrency::medals && currency != AcademyCurrency::badges))
        return false;
    const auto &offer = c.academy->groups[group][slot];
    const auto it = data.commanders.find(offer.commander);
    const auto &hq = headquarters(c);
    if (offer.commander != expected_commander || it == data.commanders.end() ||
        offer.medals != it->second.medals || offer.badges != it->second.badges ||
        rules::owns_commander(hq, offer.commander) || c.unlocked_commander_slots < 1 ||
        c.unlocked_commander_slots > 12 ||
        hq.commander_roster.size() >= static_cast<std::size_t>(c.unlocked_commander_slots))
        return false;
    const int price = currency == AcademyCurrency::medals ? offer.medals : offer.badges;
    return price > 0 && (currency == AcademyCurrency::medals ? hq.medals : c.badges) >= price;
}
bool buy_academy_commander(CareerState &c, const rules::CombatDefinitions &defs, const AcademyCatalog &data,
                          int group, int slot, int expected_commander, AcademyCurrency currency) {
    if (!academy_purchase_available(c, data, group, slot, expected_commander, currency))
        return false;
    auto &offer = c.academy->groups[group][slot];
    auto next = headquarters(c);
    auto commander = rules::make_headquarters_commander(defs, offer.commander);
    if (!next.reserve_commanders.emplace(offer.commander, std::move(commander)).second)
        throw std::invalid_argument("Unregistered academy commander in reserve");
    next.commander_roster.push_back(offer.commander);
    if (currency == AcademyCurrency::medals)
        next.medals -= offer.medals;
    else
        c.badges -= offer.badges;
    headquarters(c) = std::move(next);
    offer.commander = -1; // Original retains both prices in the empty purchased slot.
    return true;
}
} // namespace ew4::runtime
