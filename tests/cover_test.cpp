#include "cover.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>

using namespace ew4::algorithms::cover;

namespace {
void require(bool ok) {
    if (!ok) throw std::runtime_error("cover fixture");
}

// Tiny exhaustive reference, including skip, not used by either adapter.
bool enumerate(std::span<const Source> sources, Amount need, std::int64_t x = 0, std::int64_t y = 0) {
    if (sources.empty()) return x >= need[0] && y >= need[1];
    const auto rest = sources.subspan(1);
    if (enumerate(rest, need, x, y)) return true;
    for (const auto& a : sources.front())
        if (enumerate(rest, need, x + a[0], y + a[1])) return true;
    return false;
}

void check(std::span<const Source> input, Amount need) {
    const auto r = evaluate(input, need);
    require(r.answer == (enumerate(input, need) ? Answer::possible : Answer::insufficient));
    require(r.joins <= 40 && r.probes <= 23 && r.charges() <= 63);
    require(r.comparisons <= 162 && r.copies <= 27);
}
} // namespace

int main() {
    check({}, {0, 0});
    check({}, {1, 0});
    const Source alternatives{Amount{6, 0}, Amount{0, 4}};
    const Source joint{Amount{2, 2}, Amount{1, 1}};
    check({&alternatives, 1}, {6, 4});
    check({&joint, 1}, {2, 2});
    check(std::array{alternatives, joint}, {8, 2});
    check(std::array{alternatives, joint}, {3, 3});

    std::array<Source, 8> data{};
    require(evaluate(data, {0, 0}).answer == Answer::unknown);
    require(evaluate({}, {-1, 0}).answer == Answer::unknown);
    data[0] = {Amount{5, 6}, Amount{4, -1}};
    require(evaluate(std::span(data).first(1), {2, 0}).answer == Answer::unknown);
    constexpr auto high = std::numeric_limits<std::int32_t>::max();
    data.fill({Amount{high, 0}, Amount{0, high}});
    check(std::span(data).first(7), {high, high});
    for (unsigned i = 0; i < 7; ++i) data[i] = {Amount{1 << i, 0}, Amount{0, 1 << i}};
    for (int target = 0; target <= 127; ++target) {
        check(std::span(data).first(7), {target, 127 - target});
        check(std::span(data).first(7), {target, 128 - target});
    }
    std::uint32_t sequence = 411;
    const auto draw = [&](int modulus) {
        sequence = sequence * 1664525U + 1013904223U;
        return static_cast<int>((sequence >> 8) % static_cast<unsigned>(modulus));
    };
    for (int i = 0; i < 2048; ++i) {
        for (auto& pair : data) for (auto& p : pair) p = {draw(9), draw(9)};
        const auto group = std::span(data).first(static_cast<unsigned>(i % 8));
        const Amount demand{draw(34), draw(34)};
        check(group, demand);
        std::reverse(group.begin(), group.end());
        check(group, demand);
    }
}
