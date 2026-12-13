#pragma once

#include "rules/movement.hpp"
#include "rules/theater_surge_types.hpp"
#include <span>

namespace ew4::rules {

// Original AI search rectangle, with exclusive right/bottom edges. It is a
// scenario fact; callers must not substitute the currently visible viewport.
struct AiSearchBounds {
    int left; int top; int right; int bottom;
    bool operator==(const AiSearchBounds&) const = default;
};
enum class AiCategory { wait = 0x1000, tactical_move = 0x2000, attack = 0x3000, strategic_move = 0x4000 };
struct AiUnitRequest {
    int source;
    std::vector<AiCategory> categories;
};
struct AiCandidate {
    int first = -1;
    int second = -1;
    int score = 0;
    bool operator==(const AiCandidate&) const = default;
};
enum class AiPlanKind { card = 0x10010, move_or_wait = 0x10020, attack = 0x10030,
                        move_attack = 0x10040, move_card = 0x10050, commander = 0x10060, manufacture = 0x10070, dispatch = 0x10080, trade = 0x10090, reform = 0x100a0, repair = 0x100b0 };
struct AiPlan {
    int card = -1;
    int source = -1;
    int intermediate = -1;
    int destination = -1;
    AiPlanKind kind = AiPlanKind::move_or_wait;
    std::optional<FrontOrder> new_front{};
    std::optional<EntryGuard> entry_guard{};
    bool operator==(const AiPlan&) const = default;
};

// First eligible unit in the authoritative territory order, not the best unit
// in the whole army. An eligible unknown behavior may request no categories.
std::optional<AiUnitRequest> first_ai_unit(const CombatSnapshot& position, int country);
int ai_tile_value(const CombatTileSnapshot& tile);
int ai_effective_strength(const CombatTileSnapshot& tile, const CombatDefinitions& definitions);
int ai_nearby_threat(const CombatSnapshot& position, const CombatDefinitions& definitions,
                     int source, AiSearchBounds bounds,
                     std::span<const std::uint8_t> visible = {});
int ai_attack_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                    int source, int target);

// Used both to compare planned routes and to guard the final march.
bool march_leaves_directive(const CombatSnapshot&, int country, int source, int destination,
                            int target, bool coord_handoff);

// Raw candidate-generation stage. Uses the existing movement and attack
// queries. Strategic movement requires the additional inputs in ai_strategy.hpp.
std::vector<AiCandidate> query_ai_candidates(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int active_country, int source,
    AiSearchBounds bounds, AiCategory category, bool world_conquest = false,
    std::span<const std::uint8_t> visible = {}, int directive_target = -1);
AiPlan select_ai_candidate(const CombatSnapshot& position, int source,
                           std::span<const AiCandidate> candidates);

} // namespace ew4::rules
