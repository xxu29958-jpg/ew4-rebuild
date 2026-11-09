#pragma once

#include <cstdint>

namespace ew4::rules {

// Arithmetic verified in the frozen ARM64 and x86_64 reference binaries.
// The future authoritative battle state owns this object; there is no shared
// process-global RNG or dependency on the platform's C library rand().
class BattleRandom {
public:
    explicit BattleRandom(std::int32_t seed = 1) noexcept;

    void seed(std::int32_t value) noexcept;
    void restore_state(std::uint64_t value) noexcept;
    [[nodiscard]] std::uint64_t state() const noexcept;

    // Reference behavior: zero returns zero WITHOUT advancing state. For a
    // nonzero divisor, advance once and return the 15-bit output % divisor.
    // Negative divisors retain the machine's signed-remainder behavior.
    [[nodiscard]] std::int32_t draw(std::int32_t divisor) noexcept;

private:
    std::uint64_t state_;
};

} // namespace ew4::rules
