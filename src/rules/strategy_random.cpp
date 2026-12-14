#include "rules/strategy_random.hpp"

#include <algorithm>
#include <cstdint>

namespace ew4::rules {
namespace {
constexpr std::uint64_t kSalt = 0x517cc1b727220a95ULL;
} // namespace

StrategyRandom::StrategyRandom(std::uint64_t seed_value) noexcept { seed(seed_value); }

void StrategyRandom::seed(std::uint64_t value) noexcept {
    const std::uint64_t mixed = algorithms::mix64(value ^ kSalt);
    state_ = mixed != 0 ? mixed : kSalt;
}

void StrategyRandom::restore_state(std::uint64_t value) noexcept { state_ = value; }

std::uint64_t StrategyRandom::state() const noexcept { return state_; }

std::uint64_t StrategyRandom::next_u64() noexcept {
    return algorithms::splitmix_next(state_);
}

std::int32_t StrategyRandom::draw(std::int32_t bound) noexcept {
    if (bound <= 0) return 0;
    const auto ubound = static_cast<std::uint64_t>(bound);
    return static_cast<std::int32_t>(next_u64() % ubound);
}

int StrategyRandom::choose_with_bounded_floor(const std::vector<BoundedFloorOption>& options,
                                              int floor_permille) noexcept {
    return algorithms::choose_with_floor(options, std::clamp(floor_permille, 0, 250),
                                         [this] { return next_u64(); });
}

} // namespace ew4::rules
