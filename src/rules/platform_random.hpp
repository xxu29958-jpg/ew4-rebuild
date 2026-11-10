#pragma once

#include <array>
#include <cstdint>

namespace ew4::rules {

// The frozen Android runtime's default rand/srandom stream, separate from
// BattleRandom. Explicit state avoids host CRT differences and global mutation.
// Only the default 128-byte/type-3 state is modeled; no initstate mode changes.
class PlatformRandom {
public:
    struct State {
        std::array<std::uint32_t,31> words{};
        std::uint32_t rear = 0;
        bool operator==(const State&) const = default;
    };
    explicit PlatformRandom(std::uint32_t seed = 1) noexcept;
    std::int32_t next() noexcept;
    std::int32_t draw(std::int32_t divisor) noexcept;
    const State& state() const noexcept { return state_; }
    void restore(const State& state);
private:
    State state_;
};
}
