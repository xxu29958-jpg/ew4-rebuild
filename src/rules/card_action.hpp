#pragma once

#include "rules/cards.hpp"

namespace ew4::rules {

// Budget owner for the order at this target, shared with the planning guard.
int card_sector(const CombatSnapshot& board, int card, int tile);

// Placement is independent of affordability and the card's global cooldown.
bool can_place_card(const CombatSnapshot& position, const CombatDefinitions& definitions,
                    int country, int card, int target);
// Player selection gate: both original queries must succeed.
bool can_play_card(const CombatSnapshot& position, const CombatDefinitions& definitions,
                   int country, int card, int target);

// Cheap physical precondition only. Authority, population, cooldown and funds
// are checked for each actual offer.
inline bool has_recruitment_space(const CombatTileSnapshot& tile) {
    return tile.active && tile.construction && !tile.unit;
}

// A read-only offer for immediate recruitment. Price is paid now, food is
// recurring. Neither a reservation nor permission to skip settlement checks.
struct RecruitQuote {
    ResourceAmounts price;
    int upkeep;
    ArmyCategory category;
    RecruitDefinition recruit;
};
std::optional<RecruitQuote> quote_recruit(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                          int country, int card, int target);

bool recruit_has_transport(const CombatCountrySnapshot& country, ArmyCategory category);

// Local card 44 effect for projections and settlement. Legality and payment
// remain with the normal card transaction.
ConstructionSnapshot upgraded_construction(ConstructionSnapshot building, bool dynamic_battlefield);

struct CardPurchaseResult {
    bool purchased = false;
    ResourceAmounts cost{}; // Quoted price; original setters separately clamp stored balances.
    bool recruited = false;
};
ResourceAmounts balance_after_card(ResourceAmounts balance, int card, const ResourceAmounts& cost);

// Settled purchase effects, matching original 58ff0 with instantaneous creation.
// Submitted commands recheck resources and placement, but the original does NOT
// recheck card cooldown here. Call can_play_card when offering a player action.
// Failure leaves the position unchanged, including on missing content errors.
CardPurchaseResult execute_card_purchase(CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int country, int card, int target);

} // namespace ew4::rules
