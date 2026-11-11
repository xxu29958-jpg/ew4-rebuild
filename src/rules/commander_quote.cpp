#include "rules/commander_quote.hpp"
#include <algorithm>
#include <stdexcept>

namespace ew4::rules {
CombatCountrySnapshot::CommanderRoster initial_country_commanders(
    const CombatSnapshot& position, const CombatDefinitions& definitions, int country) {
    CombatCountrySnapshot::CommanderRoster result{-1,-1,-1,-1,-1,-1,-1,-1};
    std::size_t count = 0;
    for (int tile : position.countries.at(country).territory_order) {
        const auto& unit = position.tiles.at(tile).unit;
        if (!unit || !unit->commander) continue;
        result[count++] = unit->commander->definition_id;
        if (count == result.size()) break;
    }
    std::stable_sort(result.begin(), result.begin() + count, [&](int left, int right) {
        return definitions.commander_profiles.at(left).rank > definitions.commander_profiles.at(right).rank;
    });
    return result;
}

std::optional<CommanderQuoteRequest> diplomacy_quote(
    const CombatSnapshot& position, int speaker_country, std::optional<int> active_country,
    int notice, PlatformRandom& random) {
    const auto& speaker = position.countries.at(speaker_country);
    if (!speaker.ai_controlled ||
        (active_country && position.countries.at(*active_country).last_command_instant)) return {};
    if (!speaker.initial_commanders)
        throw std::invalid_argument("Diplomacy requires the frozen initial commander roster");
    const int commander = speaker.initial_commanders->front();
    if (commander < 0) return {};
    if (notice < 0 || notice > 3) throw std::invalid_argument("Unknown diplomacy notice");
    const auto kind = static_cast<CommanderQuoteKind>(static_cast<int>(CommanderQuoteKind::alliance_protest) + notice);
    // Original 0x5a610 samples even when SceneGame/commander presentation is absent.
    return CommanderQuoteRequest{kind, speaker_country, commander, random.draw(4) + 1};
}

int quote_variant_count(CommanderQuoteKind kind) {
    switch (kind) {
    case CommanderQuoteKind::death:
    case CommanderQuoteKind::kill:
    case CommanderQuoteKind::capture: return 6;
    case CommanderQuoteKind::alliance_protest:
    case CommanderQuoteKind::alliance_neutral:
    case CommanderQuoteKind::neutral_protest:
    case CommanderQuoteKind::declare_war: return 4;
    }
    return 0;
}
}
