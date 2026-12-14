#include "rules/cards.hpp"

#include <algorithm>
#include <stdexcept>

namespace ew4::rules {

bool city_remounts(const CombatCountrySnapshot& country, const CombatTileSnapshot& tile) {
    return tile.construction && tile.construction->type == 0 && tile.fire == 0 &&
           country.reform_level(ReformTrack::army_org) > 0;
}
std::optional<int> army_card(const CombatDefinitions& definitions, int army_type, int grade) {
    if (army_type<0 || army_type>=22 || grade<0 || grade>=3) throw std::invalid_argument("Army card lookup outside original bounds");
    // The original lookup uses a fixed type/grade -> card ID table (1b6240),
    // not a search of each card's army field. Missing real definitions must
    // fail; only genuinely absent grades return no card.
    constexpr std::array<std::array<int,3>,22> ids{{
        {0,1,2},{3,4,5},{6,7,8},{9,10,11},{12,13,14},{15,16,-1},
        {17,18,-1},{19,20,-1},{21,22,-1},{23,24,-1},
        {25,26,-1},{27,28,-1},{29,30,-1},{31,32,-1},
        {33,-1,-1},{34,-1,-1},{35,-1,-1},{36,-1,-1},
        {37,-1,-1},{38,-1,-1},{39,-1,-1},{40,-1,-1}
    }};
    const int id=ids.at(army_type).at(grade);
    if (id<0) return {};
    (void)definitions.cards.at(id);
    return id;
}

ResourceAmounts card_cost(const CombatDefinitions& definitions, int card, const CombatTileSnapshot* target) {
    const auto& definition=definitions.cards.at(card);
    ResourceAmounts result{definition.money,definition.industry,0};
    if (!target) return result;
    const auto skill=[&](int id) { return target->unit && commander_has_skill(definitions,*target->unit,id); };
    if ((card==43 && skill(25)) || (card==41 && skill(27))
        || (card==42 && skill(28)) || (card==46 && skill(26))) result.money/=2;
    if (card==44 && target->construction) {
        // Frozen x86_64 tables 1b5e90 / 1b5e70; independent of building level.
        constexpr std::array<int,5> money{65,60,80,75,40},industry{0,20,5,10,0};
        const int type=target->construction->type;
        result.money=money.at(type);result.industry=industry.at(type);
        if (skill(30)) { result.money=result.money*6/10;result.industry=result.industry*6/10; }
    } else if (card==45 && target->unit) {
        // At the veteran cap the raw price lookup is zero; action eligibility
        // is a separate consumer and must reject unavailable training.
        constexpr std::array<int,6> training_money{30,45,70,105,160,0};
        result.money=training_money.at(target->unit->veteran_level);
        result.food=3*definitions.armies.at(target->unit->definition_index).consumption;
    }
    return result;
}

std::optional<ResourceAmounts> affordable_card_cost(const CombatCountrySnapshot& country,
    const CombatDefinitions& definitions, int card, const CombatTileSnapshot* target) {
    if (country.card_cooldowns.at(card) > 0) return {};
    const auto cost = card_cost(definitions, card, target);
    if (country.resources.money < cost.money || country.resources.industry < cost.industry ||
        country.resources.food < cost.food) return {};
    return cost;
}

bool can_afford_card(const CombatCountrySnapshot& country, const CombatDefinitions& definitions,
                     int card, const CombatTileSnapshot* target) {
    return affordable_card_cost(country, definitions, card, target).has_value();
}

int ai_purchase_capacity(const CombatCountrySnapshot& country, const CombatDefinitions& definitions,
                         int type_or_card, int grade) {
    const auto id=(type_or_card>=41 && type_or_card<=43) || type_or_card==46
        ? std::optional<int>{type_or_card} : army_card(definitions,type_or_card,grade);
    if (!id || !can_afford_card(country,definitions,*id)) return 0;
    const auto& card=definitions.cards.at(*id);
    if (card.money==0) throw std::domain_error("Original AI purchase capacity divides by zero for a zero money price");
    int count=country.resources.money/card.money;
    if (card.industry>0) count=std::min(count,country.resources.industry/card.industry);
    return std::min(count,127);
}
} // namespace ew4::rules
