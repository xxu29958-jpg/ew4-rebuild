#pragma once
#include "rules/movement.hpp"
#include "rules/theater_surge_types.hpp"

namespace ew4::rules {
struct SurgeBoard {
    const CombatSnapshot& board;
    const CombatDefinitions& defs;
    int country, round;
    std::span<const std::uint8_t> visible;
};
// Forecast input names an executable opening and its resulting vanguard position.
struct ForecastEntry { SurgeBoard view; int vanguard_landing; };
struct SettledEntry { SurgeBoard view; };
enum class EntryFailure { none, mandate, identity, conflict, immobile, target, prerequisite, occupied, path, capacity };
struct SurgePath {
    EntryFailure failure = EntryFailure::mandate;
    std::uint64_t reserve_id = 0;
    int source = -1, landing = -1, remaining = 0;
    std::vector<int> path{};
    explicit operator bool() const { return failure == EntryFailure::none; }
};
struct ConditionalEntry : SurgePath { int eta_if_clear = 0; };
struct VerifiedEntry : SurgePath {};
int surge_role_tile(const SurgeBoard&, std::uint64_t);
std::optional<SurgeIntent> selected_surge(const SurgeBoard&);
ConditionalEntry can_complete_second_echelon_entry(const ForecastEntry&, const SurgeIntent&, int landing);
VerifiedEntry can_complete_second_echelon_entry(const SettledEntry&, const SurgeIntent&, int landing);
} // namespace ew4::rules
