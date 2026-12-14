#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace ew4::algorithms {

inline constexpr std::uint64_t splitmix_stride = UINT64_C(0x9e3779b97f4a7c15);

constexpr std::uint64_t mix64(std::uint64_t x) noexcept {
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

// A hash combine does not advance a stream or avalanche its accumulator.
constexpr std::uint64_t combine64(std::uint64_t state, std::uint64_t value) noexcept {
    return state ^ (value + splitmix_stride + (state << 6) + (state >> 2));
}

constexpr std::uint64_t splitmix_next(std::uint64_t& state) noexcept {
    state += splitmix_stride;
    return mix64(state);
}

struct SplitMix64 {
    std::uint64_t state = UINT64_C(0x243f6a8885a308d3);

    constexpr void mix(std::uint64_t value) noexcept { state = mix64(combine64(state, value)); }
    constexpr std::uint64_t next() noexcept { return splitmix_next(state); }
    static constexpr double to_unit(std::uint64_t word) noexcept {
        return static_cast<double>(word >> 11) * 0x1p-53;
    }
    constexpr double uniform() noexcept { return to_unit(next()); }
    constexpr int next_int(int bound) noexcept {
        if (bound <= 1) return 0;
        return static_cast<int>(next() % static_cast<std::uint64_t>(bound));
    }
    constexpr bool chance(int percent) noexcept { return next_int(100) < percent; }
};

// Each candidate replays the same numbered worlds. World 0 is modal and
// consumes no randomness. World 1 starts one step past the seed as before.
// Other worlds use disjoint intervals *in the same seed's sequence*. This
// prevents reusing words by construction, not all statistical dependence.
class ScenarioStream {
public:
    static constexpr std::uint64_t max_number = 65535;
    static constexpr std::uint64_t capacity = UINT64_C(1) << 32;

    constexpr ScenarioStream(std::uint64_t seed, std::uint64_t number, std::uint64_t consumed = 0) {
        const auto limit = number ? capacity : 0;
        if (number > max_number || consumed > limit)
            throw std::out_of_range("invalid scenario number or offset");
        remaining_ = limit - consumed;
        if (number)
            rng_.state = seed + splitmix_stride * (1 + (number - 1) * spacing + consumed);
    }

    constexpr std::uint64_t remaining() const noexcept { return remaining_; }
    constexpr std::uint64_t next() {
        if (!remaining_) throw std::out_of_range("scenario stream exhausted");
        --remaining_;
        return rng_.next();
    }
    constexpr double uniform() { return SplitMix64::to_unit(next()); }

private:
    // Spacing in sequence positions, odd to avoid fixed low bits at equal
    // offsets. Positions cannot wrap. Multiplication by the odd generator
    // stride and translation by a seed are permutations modulo 2^64.
    static constexpr std::uint64_t spacing = UINT64_C(0x9e3779b97f4b);
    static_assert((spacing & splitmix_stride & 1) && spacing >= capacity);
    static_assert(max_number - 1 <= (UINT64_MAX - 1 - capacity) / spacing);
    SplitMix64 rng_{};
    std::uint64_t remaining_ = 0;
};

struct WeightedOption {
    int id = 0;
    int weight = 0;
    bool feasible = true;
};

// Legal positive weights only. The caller owns the cap on the exploration
// floor. The span is immutable and all effective weights must fit int64_t.
template<class Draw>
int choose_with_floor(std::span<const WeightedOption> options, int floor_permille, Draw&& draw) {
    std::int64_t base = 0;
    std::size_t count = 0;
    int last = -1;
    for (const auto& option : options) {
        if (!option.feasible || option.weight <= 0) continue;
        base += option.weight;
        last = option.id;
        ++count;
    }
    if (count < 2) return last;
    const std::int64_t floor = floor_permille > 0
        ? std::max<std::int64_t>(1, base * floor_permille / 1000) : 0;
    std::int64_t total = 0;
    for (const auto& option : options)
        if (option.feasible && option.weight > 0) total += std::max<std::int64_t>(option.weight, floor);
    auto roll = draw() % static_cast<std::uint64_t>(total);
    for (const auto& option : options) {
        if (!option.feasible || option.weight <= 0) continue;
        const auto weight = static_cast<std::uint64_t>(std::max<std::int64_t>(option.weight, floor));
        if (roll < weight) return option.id;
        roll -= weight;
    }
    return last;
}

// Nonempty normalized categorical support. Preserve first ties and the
// original subtractive CDF, including its last bucket for rounding residue.
template<class Probability, class Uniform>
std::size_t categorical(std::size_t size, bool modal, Probability&& probability, Uniform&& uniform) {
    std::size_t h = 0;
    if (modal) {
        for (std::size_t i = 1; i < size; ++i)
            if (probability(i) > probability(h)) h = i;
    } else {
        double u = uniform();
        while (h + 1 < size && (u -= probability(h)) >= 0) ++h;
    }
    return h;
}

// Weighted reservoir of size one. Offer only eligible items in stable order.
// Each eligible item (including a zero weight) consumes one draw in sample mode.
struct WeightedReservoir {
    double best = -1;
    double total = 0;
    template<class Uniform>
    bool offer(double weight, bool modal, Uniform&& uniform) {
        total += weight;
        if (modal ? weight > best : uniform() * total < weight) {
            best = weight;
            return true;
        }
        return false;
    }
    bool mode_at_least_absence(double present, double scale) const noexcept {
        return total > 0 && best / total * present >= scale - present;
    }
};

} // namespace ew4::algorithms
