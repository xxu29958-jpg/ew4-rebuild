#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace ew4::search {

// The exact offers that could win the last comparison, in its original order.
// Independently deepened branches and adaptive tree visits are not a common
// panel even if their visit counts happen to match.
enum class Comparison { none, individual, shared };

struct Adjudication {
    Comparison basis = Comparison::none;
    std::vector<int> slots;
    bool operator==(const Adjudication&) const = default;
};

struct Completion {
    std::optional<int> value;
    int witness = -1;
    int support = 0;
    int ties = 0;
    bool operator==(const Completion&) const = default;
};

// levels[0] is unrestricted. Each subsequent level fixes one more decision
// to that of the reference, allowing all remaining choices to be reoptimized.
template<std::size_t Depth>
struct ConditionalPath {
    static constexpr std::size_t depth = Depth;
    int reference = -1;
    std::array<Completion, Depth + 1> levels{};
    bool operator==(const ConditionalPath&) const = default;

    std::optional<std::int64_t> cost(std::size_t level) const {
        if (!level || level > Depth) throw std::out_of_range("conditional path level");
        const auto before = levels[level - 1].value;
        const auto after = levels[level].value;
        if (!before || !after) return std::nullopt;
        return static_cast<std::int64_t>(*before) - *after;
    }
};

// Read each completed score, and each common prefix length, only once.
// Updating in pool order preserves first-maximum semantics even on exact
// ties. No new samples, candidate copies, sorting or dynamic allocations.
// For depth zero this is also the ordinary scalar choice on a mixed pool.
template<std::size_t Depth, class Match, class Score, class Prefer>
ConditionalPath<Depth> maximize_completions(std::span<const int> slots, int reference,
                                           Match match, Score score, Prefer prefer) {
    ConditionalPath<Depth> path;
    path.reference = reference;
    for (int slot : slots) {
        if (slot < 0) throw std::invalid_argument("invalid slot");
        const auto last = static_cast<std::size_t>(match(slot));
        if (last > Depth) throw std::invalid_argument("invalid completion");
        const int value = score(slot);
        for (std::size_t i = 0; i <= last; ++i) {
            auto& best = path.levels[i];
            ++best.support;
            if (!best.value || value > *best.value) {
                best.value = value;
                best.witness = slot;
                best.ties = 1;
            } else if (value == *best.value) {
                ++best.ties;
                if (prefer(slot, best.witness)) best.witness = slot;
            }
        }
    }
    return path;
}

// A query may condition on an offer eliminated before the shared panel.
// Such an offer contributes no score. Its ancestors may still have support.
// A tie witness is illustrative, preferring the actual winner when present.
template<std::size_t Depth, class Report, class Common>
ConditionalPath<Depth> condition(const Report& result, int reference, Common common) {
    const auto& base = result.candidates.at(reference);
    const auto& pool = result.adjudicated;
    if (pool.basis != Comparison::shared) return {};
    return maximize_completions<Depth>(pool.slots, reference,
        [&](int i) { return common(base, result.candidates.at(i)); },
        [&](int i) { return result.candidates.at(i).total_score; },
        [&](int i, int) { return i == result.chosen_candidate_id; });
}

} // namespace ew4::search
