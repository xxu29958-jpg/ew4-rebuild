#include "rules/platform_random.hpp"

#include <bit>
#include <stdexcept>

namespace ew4::rules {

PlatformRandom::PlatformRandom(std::uint32_t seed) noexcept {
    state_.words[0] = seed;
    for (std::size_t index = 1; index < state_.words.size(); ++index) {
        const auto previous = std::bit_cast<std::int32_t>(state_.words[index - 1]);
        auto value = (std::int64_t{previous} * 16807) % 2147483647;
        if (value <= 0) value += 2147483647;
        state_.words[index] = static_cast<std::uint32_t>(value);
    }
    for (int index = 0; index < 310; ++index) (void)next();
}

std::int32_t PlatformRandom::next() noexcept {
    const auto front = (state_.rear + 3) % 31;
    state_.words[front] += state_.words[state_.rear];
    const auto result = state_.words[front] >> 1;
    state_.rear = (state_.rear + 1) % 31;
    return static_cast<std::int32_t>(result);
}

std::int32_t PlatformRandom::draw(std::int32_t divisor) noexcept {
    if (divisor == 0) return 0;
    return next() % divisor;
}

void PlatformRandom::restore(const State& state) {
    if (state.rear >= state.words.size()) throw std::invalid_argument("Platform RNG cursor outside state");
    state_ = state;
}
}
