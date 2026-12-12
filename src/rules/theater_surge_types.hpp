#pragma once
#include <compare>
#include <cstdint>

namespace ew4::rules {
enum class SurgeLanding { capture, screen };
// Only applied strikes by a bound role against the designated target
// advance this sequence. Check occupancy immediately, before another strike.
enum class SurgeStrike { preparation, vanguard };
constexpr bool surge_defender_matches(SurgeStrike strike, bool occupied) noexcept {
    return strike == SurgeStrike::preparation ? occupied : !occupied;
}
struct SurgeIntent {
    int country = -1, round = 0, sector = -1, target = -1, approach = -1;
    std::uint64_t defender = 0, vanguard = 0, reserve = 0, prep = 0;
    auto operator<=>(const SurgeIntent&) const = default;
};
struct EntryGuard {
    SurgeIntent intent{};
    int source = -1, landing = -1;
    SurgeLanding kind = SurgeLanding::capture;
    bool operator==(const EntryGuard&) const = default;
};
} // namespace ew4::rules
