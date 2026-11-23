#include "rules/strategy_random.hpp"

#include <algorithm>
#include <cstdint>

namespace ew4::rules {
namespace {
constexpr std::uint64_t kSalt = 0x517cc1b727220a95ULL;

std::uint64_t mix64(std::uint64_t z) noexcept {
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
} // namespace

StrategyRandom::StrategyRandom(std::uint64_t seed_value) noexcept { seed(seed_value); }

void StrategyRandom::seed(std::uint64_t value) noexcept {
    const std::uint64_t mixed = mix64(value ^ kSalt);
    state_ = mixed != 0 ? mixed : kSalt;
}

void StrategyRandom::restore_state(std::uint64_t value) noexcept { state_ = value; }

std::uint64_t StrategyRandom::state() const noexcept { return state_; }

std::uint64_t StrategyRandom::next_u64() noexcept {
    state_ += 0x9e3779b97f4a7c15ULL;
    return mix64(state_);
}

std::int32_t StrategyRandom::draw(std::int32_t bound) noexcept {
    if (bound <= 0) return 0;
    const auto ubound = static_cast<std::uint64_t>(bound);
    return static_cast<std::int32_t>(next_u64() % ubound);
}

int StrategyRandom::choose_with_bounded_floor(const std::vector<BoundedFloorOption>& options,
                                              int floor_permille) noexcept {
    std::vector<BoundedFloorOption> legal;
    legal.reserve(options.size());
    std::int64_t base_sum = 0;
    for (const auto& opt : options) {
        if (!opt.feasible || opt.weight <= 0) continue;
        legal.push_back(opt);
        base_sum += opt.weight;
    }
    if (legal.empty()) return -1;
    if (legal.size() == 1) return legal.front().id;

    const int clamped_floor = std::clamp(floor_permille, 0, 250);
    const std::int64_t floor_weight =
        clamped_floor > 0 ? std::max<std::int64_t>(1, (base_sum * clamped_floor) / 1000) : 0;

    std::int64_t total = 0;
    std::vector<std::int64_t> effective;
    effective.reserve(legal.size());
    for (const auto& opt : legal) {
        const std::int64_t w = std::max<std::int64_t>(opt.weight, floor_weight);
        effective.push_back(w);
        total += w;
    }
    if (total <= 0) return legal.front().id;

    const std::uint64_t roll = next_u64() % static_cast<std::uint64_t>(total);
    std::int64_t acc = 0;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        acc += effective[i];
        if (roll < static_cast<std::uint64_t>(acc)) return legal[i].id;
    }
    return legal.back().id;
}

} // namespace ew4::rules
