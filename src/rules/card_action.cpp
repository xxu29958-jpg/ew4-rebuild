#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/morale.hpp"
#include "rules/unit_progression.hpp"
#include "rules/resources.hpp"

#include <algorithm>
#include <stdexcept>

namespace ew4::rules {
ConstructionSnapshot upgraded_construction(ConstructionSnapshot building, bool dynamic_battlefield) {
    ++building.level;
    building.used = true;
    if (dynamic_battlefield) {
        building.prosperity = std::min(100, building.prosperity + 6);
        building.population += 15;
    }
    return building;
}

int card_sector(const CombatSnapshot& board, int card, int tile) {
    const auto& unit = board.tiles.at(tile).unit;
    return unit && card != 44 ? unit->command_sector : site_sector(board,tile);
}

namespace {
bool has_action(const CombatUnitSnapshot& unit) {
    return (unit.movement > 0 && unit.morale != -3)
        || (unit.fort_cooldown <= 0 && !unit.attack_blocked);
}

const CombatTileSnapshot* target_tile(const CombatSnapshot& position, int target) {
    if (target < 0 || static_cast<std::size_t>(target) >= position.tiles.size()) return nullptr;
    return &position.tiles.at(target);
}

const ArmyProfile* purchased_army(const CombatDefinitions& definitions, const CombatCountrySnapshot& owner,
                                  const CardDefinition& card) {
    return find_army(definitions, owner.army_country_name, card.army_type,
                     card.kind == CardKind::fortress ? 0 : card.grade);
}

// Reuse the profile if dynamic placement already required its category.
// Classic placement and UI queries need no catalog lookup for an army.
bool check_placement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                     int country_id, int card_id, int target, const ArmyProfile*& profile) {
    const auto& country = position.countries.at(country_id);
    const auto& card = definitions.cards.at(card_id);
    const auto* tile = target_tile(position, target);
    if (!tile || !tile->active) return false;
    const bool site_order = card.kind == CardKind::recruit || card.kind == CardKind::fortress || card_id == 44;
    if (site_order ? !commands_site(position, country_id, target) : !commands_unit(position, country_id, target))
        return false;
    switch (card.kind) {
    case CardKind::recruit: {
        if (!has_recruitment_space(*tile) || country.army_technology.at(card.army_type) < 0) return false;
        if (position.dynamic_battlefield) {
            profile = purchased_army(definitions, country, card);
            if (!profile || !can_city_recruit_dynamic(*tile->construction, definitions.armies.at(profile->definition_index).category))
                return false;
        }
        if (card.army_type == 6 && card.grade == 0 && city_remounts(country,*tile)) return true;
        const auto& building = *tile->construction;
        const auto& recruits = definitions.construction_recruits.at(building.type).at(building.level - 1);
        return std::any_of(recruits.begin(), recruits.end(), [&](const auto& recruit) {
            return recruit.army_type == card.army_type && recruit.grade >= card.grade;
        });
    }
    case CardKind::fortress:
        return !tile->unit && country.army_technology.at(card.army_type) >= 0
            && !country.turn_flag78 && !tile->construction
            && definitions.terrain_type_by_id.at(tile->terrain_id) != 1;
    case CardKind::installation:
        return tile->country == country_id && !tile->construction && tile->unit && !tile->installation
            && definitions.armies.at(tile->unit->definition_index).category == ArmyCategory::infantry
            && has_action(*tile->unit);
    case CardKind::special:
        if (card_id == 44) {
            if (!tile->construction || tile->construction->used) return false;
            if (position.dynamic_battlefield && tile->construction->durability < 30) return false;
            return tile->construction->level < definitions.construction_maximum_level.at(tile->construction->type);
        }
        if (!tile->unit) return false;
        if (card_id == 45) return tile->unit->commander && has_action(*tile->unit)
            && tile->unit->commander->training > tile->unit->veteran_level;
        if (card_id == 46) return !tile->unit->transported
            && definitions.armies.at(tile->unit->definition_index).category != ArmyCategory::navy;
        throw std::invalid_argument("Unclassified special card");
    }
    throw std::invalid_argument("Unclassified card kind");
}

std::optional<ResourceAmounts> playable_card_cost(const CombatSnapshot& position, const CombatDefinitions& definitions,
    int country, int card, int target, const ArmyProfile*& profile) {
    if (!check_placement(position, definitions, country, card, target, profile)) return {};
    const auto price = affordable_card_cost(position.countries.at(country), definitions, card, target_tile(position, target));
    if (!price || !position.city_industry) return price;
    const auto funds = sector_funds(position, country, card_sector(position, card, target));
    if (funds.money < price->money || funds.industry < price->industry) return {};
    return price;
}
} // namespace

bool can_place_card(const CombatSnapshot& position, const CombatDefinitions& definitions,
                    int country_id, int card_id, int target) {
    const ArmyProfile* profile = nullptr;
    return check_placement(position, definitions, country_id, card_id, target, profile);
}

ResourceAmounts balance_after_card(ResourceAmounts balance, int card, const ResourceAmounts& cost) {
    balance.money = adjust_resource_balance(balance.money, -cost.money);
    if (card == 45) balance.food = adjust_resource_balance(balance.food, -cost.food);
    else balance.industry = adjust_resource_balance(balance.industry, -cost.industry);
    return balance;
}

bool can_play_card(const CombatSnapshot& position, const CombatDefinitions& definitions,
                   int country, int card, int target) {
    const ArmyProfile* profile = nullptr;
    return playable_card_cost(position, definitions, country, card, target, profile).has_value();
}

std::optional<RecruitQuote> quote_recruit(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                          int country, int card, int target) {
    const auto it = definitions.cards.find(card);
    if (it == definitions.cards.end() || it->second.kind != CardKind::recruit) return {};
    const auto& spec = it->second;
    const ArmyProfile* profile = nullptr;
    const auto price = playable_card_cost(position, definitions, country, card, target, profile);
    if (!price) return {};
    if (!profile) profile = purchased_army(definitions, position.countries.at(country), spec);
    if (!profile) return {};
    const auto& army = definitions.armies.at(profile->definition_index);
    return RecruitQuote{*price, army.consumption, army.category, {spec.army_type, spec.grade}};
}

bool recruit_has_transport(const CombatCountrySnapshot& country, ArmyCategory category) {
    const int level = std::max(country.transport_technology,country.reform_level(ReformTrack::navy_transport));
    return (category == ArmyCategory::infantry && level > 0) || (category == ArmyCategory::cavalry && level > 1)
        || (category == ArmyCategory::artillery && level > 2);
}

CardPurchaseResult execute_card_purchase(CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int country_id, int card_id, int target) {
    const auto& country = position.countries.at(country_id);
    const auto cost = card_cost(definitions, card_id, target_tile(position, target));
    const ArmyProfile* profile = nullptr;
    if (!check_placement(position, definitions, country_id, card_id, target, profile)) return {};
    const int sector = card_sector(position,card_id,target);
    const auto funds = sector_funds(position,country_id,sector);
    if (funds.money < cost.money || funds.industry < cost.industry || funds.food < cost.food) return {};

    const auto& card = definitions.cards.at(card_id);
    auto changed = position;
    auto& owner = changed.countries.at(country_id);
    auto& tile = changed.tiles.at(target);
    const bool recruited = card.kind == CardKind::recruit || card.kind == CardKind::fortress;
    if (recruited) {
        if (!profile) profile = purchased_army(definitions, owner, card);
        if (!profile) return {};
        const auto& army = definitions.armies.at(profile->definition_index);
        CombatUnitSnapshot unit{profile->definition_index, army.base_strength, army.base_strength, 0, 0, 0, {}};
        unit.identity = allocate_unit_identity(changed);
        if (changed.player_sector >= 0) unit.command_sector = changed.geographic_sectors.at(target);
        unit.movement = army.movement;
        unit.attack_available_cached = true;
        tile.unit = unit;
        // Original attachment refreshes the surrounding morale before applying
        // recruitment technology, transport flags and fortress construction time.
        update_neighbor_morale(changed, definitions, target);
        tile.unit->movement = 0;
        tile.unit->attack_blocked = true;
        tile.unit->veteran_level = std::max(owner.army_technology.at(army.type), 0);
        const auto track = army.category == ArmyCategory::navy ? ReformTrack::navy_transport :
                           army.category == ArmyCategory::fort ? ReformTrack::ordnance_fort : ReformTrack::army_org;
        if (int level = owner.reform_level(track))
            tile.unit->veteran_level = std::min(5,tile.unit->veteran_level + level);
        if (card.kind == CardKind::fortress) {
            tile.unit->fort_cooldown = card.build_rounds;
            tile.installation.reset();
            tile.installation_durability = 100;
            owner.turn_flag78 = true;
        } else {
            tile.unit->transported = recruit_has_transport(owner,army.category);
            if (changed.dynamic_battlefield && tile.construction) {
                consume_recruit_manpower(*tile.construction, army.category);
                tile.battlefield_scars |= std::uint8_t{0x04u};
            }
        }
    } else if (card.kind == CardKind::installation) {
        if (card_id < 41 || card_id > 43) throw std::invalid_argument("Unclassified installation card");
        tile.installation = card_id - 41;
        tile.installation_durability = 100;
        tile.unit->movement = 0;
        tile.unit->attack_blocked = true;
    } else if (card_id == 44) {
        tile.construction = upgraded_construction(*tile.construction, changed.dynamic_battlefield);
    } else if (card_id == 45) {
        promote_veteran(*tile.unit);
        tile.unit->movement = 0;
        tile.unit->attack_blocked = true;
    } else if (card_id == 46) {
        tile.unit->transported = true;
    } else {
        throw std::invalid_argument("Unclassified card purchase effect");
    }
    owner.resources = balance_after_card(owner.resources, card_id, cost);
    book_sector_transaction(changed,country_id,sector,country.resources);
    position = std::move(changed);
    return {true, cost, recruited};
}
} // namespace ew4::rules
