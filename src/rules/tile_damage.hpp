#pragma once
#include "rules/battle_outcome.hpp"
#include "rules/battle_random.hpp"
#include "rules/platform_random.hpp"
#include "rules/headquarters.hpp"
#include "rules/commander_quote.hpp"

namespace ew4::rules {
struct TileDamageInput {
    std::int32_t tile;
    std::int32_t damage;
    std::optional<std::int32_t> killer_country;
    std::int32_t killer_commander = -1;
    std::optional<std::int32_t> active_country{};
    bool instant = false; // Active country's command flag; affects RNG as well as visuals.
};
enum class TileDamageStatus { applied, no_unit, headquarters_lifecycle_required };
struct TileDamageResult {
    TileDamageStatus status;
    bool died = false;
    bool deferred_visual_removal = false;
    bool battle_ended = false;
    std::vector<std::int32_t> removed_units{};
    std::vector<TerritoryChange> territory_changes{};
    std::vector<std::int32_t> consumed_events{};
    std::vector<std::int32_t> dialogue_requests{};
    std::vector<std::int32_t> morale_changes{};
    std::vector<CommanderQuoteRequest> quotes{};
};
// Original tile damage consumer, not a complete/legal attack command. Awards,
// weapon effects, neighbor refresh and attack flags belong to its callers.
// All authoritative state and both RNGs commit together, including event effects.
TileDamageResult apply_tile_damage(CombatSnapshot& position, const CombatDefinitions& definitions,
                                  const TileDamageInput& input, BattleRulesContext& battle,
                                  BattleRandom& random, PlatformRandom& platform_random,
                                  HeadquartersState* headquarters = nullptr);
}
