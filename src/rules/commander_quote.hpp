#pragma once
#include "rules/combat_inputs.hpp"
#include "rules/platform_random.hpp"

namespace ew4::rules {
enum class CommanderQuoteKind {
    death, kill, capture, alliance_protest, alliance_neutral, neutral_protest, declare_war
};
struct CommanderQuoteRequest {
    CommanderQuoteKind kind;
    std::int32_t country;
    std::int32_t commander;
    std::int32_t variant; // 1..6 for unit quotes, 1..4 for diplomacy; never sampled by the renderer.
    bool operator==(const CommanderQuoteRequest&) const = default;
};
CombatCountrySnapshot::CommanderRoster initial_country_commanders(
    const CombatSnapshot& position, const CombatDefinitions& definitions, std::int32_t country);
std::optional<CommanderQuoteRequest> diplomacy_quote(
    const CombatSnapshot& position, std::int32_t speaker_country, std::optional<std::int32_t> active_country,
    std::int32_t notice, PlatformRandom& random);
int quote_variant_count(CommanderQuoteKind kind);
}
