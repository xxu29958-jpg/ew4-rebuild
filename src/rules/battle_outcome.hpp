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
enum class ConquestEntryMode : std::int32_t {
    classic = 0,
    hegemony_objectives = 1,
    global_conquest = 2,
};

struct HegemonyObjectiveState {
    bool operator==(const HegemonyObjectiveState&) const = default;
    std::uint32_t goal_version = 1;
    std::vector<std::int32_t> required_tiles{};
    std::int32_t hold_rounds_required = 2;
    std::int32_t hold_rounds_current = 0;
    std::int32_t last_checked_round = 0;
    std::int32_t required_allies_or_controlled = 0;
    bool achieved = false;
    std::int32_t achieved_round = 0;
    bool continuing_after_victory = false;
    bool reward_settled = false;
};

struct HegemonyProgress {
    std::int32_t controlled = 0;
    std::int32_t total = 0;
    std::int32_t hold_current = 0;
    std::int32_t hold_required = 0;
    bool all_controlled = false;
    bool achieved = false;
    std::int32_t achieved_round = 0;
    bool continuing = false;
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
    ConquestEntryMode entry_mode = ConquestEntryMode::classic;
    HegemonyObjectiveState hegemony{};
};
bool country_is_defeated(const CombatSnapshot& position, std::int32_t country);
bool country_is_defeated_unchecked(const CombatSnapshot& position, std::int32_t country);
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
void initialize_theater_hegemony(const CombatSnapshot& position, BattleRulesContext& context,
                                 bool global_conquest, std::int32_t hold_rounds_required = 2);
[[nodiscard]] HegemonyProgress evaluate_hegemony_progress(const CombatSnapshot& position,
                                                          const BattleRulesContext& context);
bool continue_after_hegemony_victory(const CombatSnapshot& position, BattleRulesContext& context);
// Outcome flags only, not dialogs/rewards/stars or next-scene transitions.
bool refresh_battle_result(const CombatSnapshot& position, BattleRulesContext& context);
} // namespace ew4::rules
