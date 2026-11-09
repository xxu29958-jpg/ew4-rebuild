#include "rules/battle_random.hpp"

namespace ew4::rules {

BattleRandom::BattleRandom(std::int32_t value) noexcept {
    seed(value);
}

void BattleRandom::seed(std::int32_t value) noexcept {
    // Both observed 64-bit ABIs sign-extend the original 32-bit seed.
    state_ = static_cast<std::uint64_t>(static_cast<std::int64_t>(value));
}

void BattleRandom::restore_state(std::uint64_t value) noexcept {
    state_ = value;
}

std::uint64_t BattleRandom::state() const noexcept {
    return state_;
}

std::int32_t BattleRandom::draw(std::int32_t divisor) noexcept {
    if (divisor == 0) {
        return 0;
    }
    // Unsigned arithmetic intentionally wraps at 64 bits, matching the two
    // reference ABIs. Keeping all 64 bits also reproduces recorded snapshots.
    state_ = state_ * 214013ULL + 2531011ULL;
    const auto output = static_cast<std::int32_t>((state_ >> 16U) & 0x7fffU);
    return output % divisor;
}

} // namespace ew4::rules
