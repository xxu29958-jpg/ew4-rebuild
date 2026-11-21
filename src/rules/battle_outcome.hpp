#pragma once
#include "rules/territory.hpp"

namespace ew4::rules {

struct BattleObjectiveMarkers {
    bool area;
    bool unit;
};

BattleObjectiveMarkers battle_objective_markers(const CombatTileSnapshot& tile);
struct TriggerEventSnapshot {
    bool operator==(const TriggerEventSnapshot&) const = default;
    std::int32_t id = -1;
    std::int32_t trigger_kind = 0;
    std::int32_t effect = 0;
    std::int32_t condition_word = 0;
    std::int32_t dialogue_id = -1;
    std::int32_t target_tile = -1;
    std::array<char,16> country_name{};
    bool consumed = false;
};
struct TavernOffer {
    std::int32_t commander = -1;
    std::int32_t money = 0;
    std::int32_t industry = 0;
    std::int32_t medals = 0;
    std::int32_t available_round = 0;
    bool operator==(const TavernOffer&) const = default;
};
struct TavernSnapshot {
    bool operator==(const TavernSnapshot&) const = default;
    std::int32_t tile = -1;
    // Preserve all serialized slots, including inactive trailing prices/rounds.
    std::array<TavernOffer,5> offers{};
    std::int32_t count = 0;
};
struct BattleRulesContext {
    bool operator==(const BattleRulesContext&) const = default;
    std::int32_t game_mode = 0;
    std::int32_t round = 1;
    std::int32_t round_limit = 0;
    std::int32_t victory_mode = 0; // Zero enables objectives as well as elimination.
    // Ongoing checks preserve an existing result, matching the original writer.
    std::optional<bool> player_won{};
    std::vector<TriggerEventSnapshot> events{};
    std::int32_t collected_medals = 0; // Original CollectMedal battle property.
    std::vector<TavernSnapshot> taverns{};
    std::vector<int> command_centers{}; // Tactical map cells in operations-atlas order.
};
bool country_is_defeated(const CombatSnapshot& position, std::int32_t country);
struct BattleStanding {
    int player_group = 0, local_group = 0;
    int human_total = 0, ai_total = 0;
    std::array<int,4> human{}, ai{}, objectives{};
    int opponents(const std::array<int,4>& counts, int group) const;
};
BattleStanding battle_standing(const CombatSnapshot& position);
std::int32_t country_objective_count(const CombatSnapshot& position, std::int32_t country);
struct CountryDefeatResult {
    std::vector<std::int32_t> removed_units{};
    std::vector<TerritoryChange> territory_changes{};
};
// The caller decides when defeat applies. Removes units, transfers land and
// buildings, releases empty sea. No kill/resource awards, morale or victory.
CountryDefeatResult transfer_defeated_country(CombatSnapshot& position, std::int32_t country,
                                             std::optional<std::int32_t> recipient);
// Outcome flags only, not dialogs/rewards/stars or next-scene transitions.
bool refresh_battle_result(const CombatSnapshot& position, BattleRulesContext& context);
} // namespace ew4::rules
