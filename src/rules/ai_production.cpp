#include "rules/ai_production.hpp"
#include <algorithm>

namespace ew4::rules {
int AiFoodMarkets::import_capacity() const {
    return std::min(160, cities * 80 + ports * 48);
}

AiFoodMarkets ai_food_markets(const CombatSnapshot& position, int country) {
    AiFoodMarkets markets;
    for (int id : position.countries.at(country).territory_order) {
        const auto& tile = position.tiles.at(id);
        if (!tile.active || !tile.construction || tile.construction->facility != 1) continue;
        if (tile.construction->type == 0) ++markets.cities;
        else ++markets.ports;
    }
    return markets;
}

AiProductionAvailability ai_production_availability(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country_id) {
    const auto& country=position.countries.at(country_id);
    AiProductionAvailability result;
    result.recruitment.fill(-1);result.installations.fill(-1);
    for (const int id : country.territory_order) {
        const auto& tile=position.tiles.at(id);
        const auto* unit=tile.unit ? &*tile.unit : nullptr;
        const int building=tile.construction ? tile.construction->type : 255;
        if (building!=255) {
            if (building>=0 && building<=3 && (!unit || (unit->movement>0 && unit->morale!=-3))) {
                const auto& recruits=definitions.construction_recruits.at(building).at(tile.construction->level-1);
                if (city_remounts(country,tile)) result.recruitment[6] = std::max(result.recruitment[6],0);
                for (const auto& recruit : recruits) {
                    const int type=recruit.army_type;
                    const bool belongs=(building==0 && type>=0 && type<=5) || (building==1 && type>=10 && type<=13)
                        || (building==2 && type>=6 && type<=9) || (building==3 && type>=14 && type<=17);
                    if (!belongs) continue;
                    // Original a9eb3 writes Ironclad grade into cavalry type 9,
                    // leaving its own type 17 slot absent. Preserve the quirk.
                    result.recruitment[type==17 ? 9 : type]=recruit.grade;
                }
            }
        } else {
            if (tile.terrain_id==1) continue;
            if (!tile.installation || *tile.installation==255) {
                for (int type=18;type<22;++type) result.recruitment[type]=0;
                if (unit) {
                    if (unit->fort_cooldown>0 || unit->attack_blocked) continue;
                    if (definitions.armies.at(unit->definition_index).category==ArmyCategory::infantry) result.installations.fill(0);
                }
            }
        }
        if (unit && !unit->transported) {
            for (const int neighbor : position.grid.neighbors(id)) {
                if (neighbor>=0 && position.tiles.at(neighbor).terrain_id==1) result.transport=0;
            }
        }
    }
    for (int type=0;type<22;++type) {
        auto& count=result.recruitment[type];
        if (count>=0) count=ai_purchase_capacity(country,definitions,type,count);
    }
    constexpr std::array<int,3> cards{41,43,42};
    for (int index=0;index<3;++index) {
        if (result.installations[index]>=0) result.installations[index]=ai_purchase_capacity(country,definitions,cards[index],0);
    }
    if (result.transport>=0) result.transport=ai_purchase_capacity(country,definitions,46,0);
    return result;
}

AiStrategyContext ai_strategy_context(const CombatDefinitions& definitions, const AiProductionAvailability& availability) {
    const auto& card=definitions.cards.at(46);
    return {availability.transport,card.money,card.industry};
}

std::optional<AiPlan> plan_ai_unit(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds, PlatformRandom& random,
    bool world_conquest, std::span<const std::uint8_t> visible, const TheaterBeliefState* belief,
    int directive_target) {
    auto context = ai_strategy_context(definitions,ai_production_availability(position,definitions,country));
    context.world_conquest = world_conquest;
    context.directive_target = directive_target;
    return plan_ai_unit(position,definitions,country,bounds,context,random,visible,belief);
}
} // namespace ew4::rules
