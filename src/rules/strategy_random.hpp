#pragma once

#include <cstdint>
#include <vector>

namespace ew4::rules {

// Independent deterministic PRNG stream for historical openings, strategic
// posture selection, and diplomatic evaluations (V3.2 §5.2-§5.3, R14).
// Its draws leave both BattleRandom and the legacy PlatformRandom state untouched.
class StrategyRandom {
  public:
    explicit StrategyRandom(std::uint64_t seed = 1) noexcept;

    void seed(std::uint64_t value) noexcept;
    void restore_state(std::uint64_t value) noexcept;
    [[nodiscard]] std::uint64_t state() const noexcept;

    [[nodiscard]] std::uint64_t next_u64() noexcept;
    // Returns 0 without advancing state when bound <= 0.
    [[nodiscard]] std::int32_t draw(std::int32_t bound) noexcept;

    struct BoundedFloorOption {
        int id = 0;
        int weight = 0;
        bool feasible = true;
    };

    // Bounded-floor dice (§5.2): filters strictly to feasible options with weight > 0,
    // guarantees every feasible candidate at least floor_permille/1000 of the base
    // weight pool, and draws once from StrategyRandom. Infeasible options are never chosen.
    [[nodiscard]] int choose_with_bounded_floor(const std::vector<BoundedFloorOption>& options,
                                                int floor_permille = 80) noexcept;

  private:
    std::uint64_t state_ = 0x517cc1b727220a95ULL;
};

} // namespace ew4::rules
