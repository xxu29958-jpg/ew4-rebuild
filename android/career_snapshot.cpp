#include "display_json.hpp"
#include "career_snapshot.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/product_grants.hpp"
#include "runtime/achievements.hpp"
#include <algorithm>
#include <sstream>

namespace ew4::android_ui {
using namespace rules;

std::string conquest_json(const std::optional<runtime::CareerState>& career,
                          const runtime::ConquestCatalog& conquests,
                          bool legacy_battle,
                          LookupLabel label) {
    if (!career || !career->conquest)
        return "null";
    const auto &p = *career->conquest;
    std::ostringstream out;
    out << "{\"scores\":[" << p.best_scores[0] << ',' << p.best_scores[1] << ',' << p.best_scores[2]
        << "],\"princesses\":[";
    for (int i = 0; i < 8; ++i) {
        if (i)
            out << ',';
        const auto &d = conquests.princesses[i];
        out << '[' << i << ',' << d.commander << ',' << d.continent << ',' << d.threshold << ','
            << p.princess_unlocked[i] << ',' << p.princess_claimed[i] << ','
            << (!legacy_battle && runtime::can_claim_princess(*career, conquests, i)) << ']';
    }
    out << "],\"countries\":[";
    bool first = true;
    for (const auto &[file, d] : conquests.scenarios) {
        if (!first)
            out << ',';
        first = false;
        out << "{\"file\":" << json_quote(file) << ",\"names\":[";
        for (std::size_t i = 0; i < p.completed_countries[d.index].size(); ++i) {
            if (i)
                out << ',';
            out << json_quote(label("name_" + p.completed_countries[d.index][i]));
        }
        out << "]}";
    }
    return out.str() + "]}";
}
std::string headquarters_json(const std::optional<runtime::CareerState>& career,
                              bool legacy_battle,
                              int selected,
                              std::uint64_t career_generation,
                              const rules::CombatDefinitions& definitions,
                              const runtime::AcademyCatalog& academy,
                              const runtime::ItemCatalog& items,
                              const runtime::CampaignCatalog& campaigns,
                              const runtime::CampaignTechnologyCatalog& technology) {
    if (!career)
        return "null";
    const auto &hq = runtime::headquarters(*career);
    const auto achievements = runtime::career_achievements(*career, campaigns);
    std::ostringstream out;
    out << "{\"medals\":" << hq.medals << ",\"badges\":" << career->badges
        << ",\"slots\":" << career->unlocked_commander_slots << ",\"legacy\":" << (legacy_battle ? "true" : "false")
        << ",\"generation\":" << career_generation
        << ",\"achievements\":{\"stars\":[" << achievements.earned_stars << ',' << achievements.available_stars
        << "],\"military\":[" << achievements.military_level << ',' << achievements.military_score
        << "],\"nobility\":[" << achievements.nobility_level << ',' << achievements.nobility_score << "]}"
        << ",\"deployment\":";
    const CombatCountrySnapshot* deployment_country = nullptr;
    if (career->battle)
        for (const auto& [id, country] : career->battle->position.countries)
            if (!country.ai_controlled) {
                deployment_country = &country;
                break;
            }
    if (deployment_country && deployment_country->headquarters_deployments &&
        deployment_country->headquarters_deployment_capacity) {
        const auto& used = *deployment_country->headquarters_deployments;
        out << "{\"limit\":" << std::max(0, *deployment_country->headquarters_deployment_capacity) << ",\"used\":[";
        for (std::size_t i = 0; i < used.size(); ++i) {
            if (i) out << ',';
            out << used[i];
        }
        out << "]}";
    } else {
        out << "null";
    }
    out << ",\"grants\":[";
    const auto &products = runtime::product_grants();
    for (std::size_t i = 0; i < products.size(); ++i) {
        if (i) out << ',';
        out << '[' << i << ',' << static_cast<int>(products[i].kind) << ',' << products[i].quantity << ','
            << (!legacy_battle && runtime::can_grant_product(*career, static_cast<int>(i))) << ']';
    }
    out << "],\"roster\":[";
    bool first = true;
    for (int id : hq.commander_roster) {
        const CommanderSnapshot *commander = nullptr;
        int tile_id = -1;
        const auto reserve = hq.reserve_commanders.find(id);
        if (reserve != hq.reserve_commanders.end())
            commander = &reserve->second;
        else if (career->battle) {
            const auto &tiles = career->battle->position.tiles;
            for (std::size_t i = 0; i < tiles.size(); ++i)
                if (tiles[i].unit && tiles[i].unit->commander && tiles[i].unit->commander->headquarters_owned &&
                    tiles[i].unit->commander->definition_id == id) {
                    commander = &*tiles[i].unit->commander;
                    tile_id = static_cast<int>(i);
                    break;
                }
        }
        if (!commander)
            throw std::runtime_error("总部将领状态缺失");
        if (!first)
            out << ',';
        first = false;
        out << '[' << id << ',' << commander->rank << ',' << commander->nobility_rank << ','
            << commander->rank_experience << ',' << commander->nobility_experience << ',' << tile_id << ','
            << commander->items[0] << ',' << commander->items[1];
        for (auto kind : {CommanderPromotion::rank, CommanderPromotion::nobility, CommanderPromotion::maximum})
            out << ',' << commander_promotion_cost(*commander, kind);
        out << ',' << (!legacy_battle && runtime::editable_commander(*career, id).commander != nullptr);
        CombatUnitSnapshot preview{};
        preview.commander = *commander;
        out << ',' << commander_strength_bonus(preview);
        preview.commander->rank = std::min(14, commander->rank + 1);
        out << ',' << commander_strength_bonus(preview) << ','
            << commander_nobility_recovery(commander->nobility_rank) << ','
            << commander_nobility_recovery(std::min(9, commander->nobility_rank + 1)) << ",[";
        for (std::size_t i = 0; i < commander->abilities.size(); ++i) {
            if (i) out << ',';
            out << commander->abilities[i];
        }
        out << "]," << commander->training << ",[";
        const auto &skills = definitions.commanders.at(id).skills;
        for (int i = 0; i < commander->active_skill_count; ++i) {
            if (i) out << ',';
            out << skills[i];
        }
        out << "]," << (!legacy_battle && runtime::can_deploy_commander(*career, selected, id)) << ",[";
        bool first_item = true;
        for (const auto &slot : career->inventory.slots)
            if (!legacy_battle && runtime::can_equip_item(*career, definitions, items, id, slot.item)) {
                if (!first_item) out << ',';
                first_item = false;
                out << slot.item;
            }
        out << "],[" << (!legacy_battle && runtime::can_unequip_item(*career, items, id, 0)) << ','
            << (!legacy_battle && runtime::can_unequip_item(*career, items, id, 1)) << "],[";
        bool first_donor = true;
        if (!legacy_battle)
            for (int donor : hq.commander_roster)
                if (const auto merged = runtime::preview_regroup(*career, definitions, id, donor)) {
                    if (!first_donor) out << ',';
                    first_donor = false;
                    CombatUnitSnapshot unit{};
                    unit.commander = *merged;
                    out << '[' << donor << ',' << merged->rank << ',' << merged->nobility_rank << ','
                        << merged->rank_experience << ',' << merged->nobility_experience << ','
                        << commander_strength_bonus(unit) << ','
                        << commander_nobility_recovery(merged->nobility_rank) << ",[";
                    for (std::size_t i = 0; i < merged->abilities.size(); ++i) {
                        if (i) out << ',';
                        out << merged->abilities[i];
                    }
                    out << "]]";
                }
        out << "]]";
    }
    out << "],\"refreshPoints\":" << hq.refresh_progress << ",\"academy\":[";
    if (career->academy)
        for (int group = 0; group < 3; ++group) {
            if (group) out << ',';
            out << '[';
            for (int slot = 0; slot < 6 - 2 * group; ++slot) {
                if (slot) out << ',';
                const auto &offer = career->academy->groups[group][slot];
                out << '[' << offer.commander << ',' << offer.medals << ',' << offer.badges << ','
                    << runtime::academy_purchase_available(*career, academy, group, slot, offer.commander,
                                                           runtime::AcademyCurrency::medals) << ','
                    << runtime::academy_purchase_available(*career, academy, group, slot, offer.commander,
                                                           runtime::AcademyCurrency::badges) << ']';
            }
            out << ']';
        }
    out << "],\"technology\":[";
    if (career->technology)
        for (int line = 0; line < 6; ++line) {
            if (line) out << ',';
            out << '[';
            for (int type = 0; type < 26; ++type) {
                if (type) out << ',';
                const int level = career->technology->levels[line][type];
                const auto cost = runtime::campaign_technology_price(technology, type, level);
                const bool allowed = !legacy_battle && cost && career->inventory.slots[0].quantity >= *cost &&
                    runtime::campaign_line_unlocked(*career->campaign, campaigns, line);
                out << '[' << level << ',' << cost.value_or(-1) << ',' << allowed << ']';
            }
            out << ']';
        }
    out << "],\"stars\":" << career->inventory.slots[0].quantity;
    out << ",\"inventory\":[";
    first = true;
    for (const auto &slot : career->inventory.slots)
        if (slot.quantity > 0) {
            if (!first)
                out << ',';
            first = false;
            const auto &item = items.items.at(slot.item);
            out << '[' << slot.item << ',' << slot.quantity << ',' << item.price * 60 / 100 << ','
                << item.consumable << ']';
        }
    out << "],\"inventorySlots\":[";
    first = true;
    for (const auto &slot : career->inventory.slots) {
        if (!first) out << ',';
        first = false;
        out << '[' << slot.item << ',' << slot.quantity << ','
            << (slot.item < 0 ? 0 : items.items.at(slot.item).price * 60 / 100) << ']';
    }
    out << "],\"shop\":[";
    first = true;
    for (int i = 0; i < 14; ++i) {
        const auto &offer = career->inventory.shop[i];
        if (offer.item < 0)
            continue;
        if (!first)
            out << ',';
        first = false;
        out << '[' << i << ',' << offer.item << ',' << items.items.at(offer.item).price << ','
            << runtime::shop_item_available(*career, items, i) << ','
            << (!legacy_battle && runtime::can_buy_item(*career, items, i)) << ']';
    }
    out << "]}";
    return out.str();
}
std::string campaigns_json(const std::optional<runtime::CareerState>& career,
                           const runtime::CampaignCatalog& campaigns,
                           LookupLabel label) {
    if (!career || !career->campaign)
        return "[]";
    std::ostringstream out;
    out << '[';
    bool first = true;
    for (const auto &[file, entry] : campaigns.scenarios) {
        const auto &progress = career->campaign->lines[entry.line][entry.mission];
        if (!first)
            out << ',';
        first = false;
        out << "{\"file\":" << json_quote(file) << ",\"line\":" << entry.line << ",\"mission\":" << entry.mission
            << ",\"stars\":" << progress.best_stars << ",\"hidden\":" << (progress.hidden ? "true" : "false")
            << ",\"available\":" << (runtime::campaign_available(*career, campaigns, file) ? "true" : "false")
            << ",\"lineUnlocked\":"
            << (runtime::campaign_line_unlocked(*career->campaign, campaigns, entry.line) ? "true" : "false")
            << ",\"country\":" << json_quote(entry.country == "-" ? "" : label("name_" + entry.country)) << '}';
    }
    return out.str() + ']';
}
std::string battle_shop_json(const std::optional<runtime::CareerState>& career,
                             bool legacy_battle,
                             int selected,
                             const runtime::ItemCatalog& items) {
    if (!career || legacy_battle || !runtime::can_open_battle_shop(*career, selected)) return "null";
    std::ostringstream out;
    const auto &tile = career->battle->position.tiles.at(selected);
    const int commander = tile.unit && tile.unit->commander ? tile.unit->commander->definition_id : -1;
    out << "{\"tile\":" << selected << ",\"commander\":" << commander << ",\"shop\":[";
    const auto &stock = runtime::battle_shop_offers(*career, selected);
    bool first = true;
    for (int i = 0; i < 14; ++i) {
        if (stock[i].item < 0) continue;
        const auto quote = runtime::quote_battle_shop_item(*career, items, selected, stock[i].item);
        if (!first) out << ',';
        first = false;
        out << '[' << i << ',' << stock[i].item << ',' << quote.buy_price << ','
            << runtime::battle_shop_item_available(*career, items, selected, i) << ','
            << runtime::can_buy_battle_shop_item(*career, items, selected, i) << ',' << quote.buy_discount << ']';
    }
    out << "],\"inventorySlots\":[";
    first = true;
    for (const auto &slot : career->inventory.slots) {
        if (!first) out << ',';
        first = false;
        const auto quote = slot.item < 0 ? runtime::BattleShopQuote{} :
            runtime::quote_battle_shop_item(*career, items, selected, slot.item);
        out << '[' << slot.item << ',' << slot.quantity << ',' << quote.sell_price << ',' << quote.sell_bonus << ']';
    }
    out << "]}";
    return out.str();
}
} // namespace ew4::android_ui
