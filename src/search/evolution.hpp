#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <type_traits>

namespace ew4::search {

// A view refers to the original genome and holds a rank and an equivalence key.
// Feedback is local to this decision. It changes selection priority without
// giving copies a paid evaluation or overwriting the genes used for crossover.
template <class Genome, class Parent, class View, class Feedback>
void rank_parents(std::span<const Genome> population, std::span<Parent> parents, int elites, int pool,
                  View view, Feedback feedback) {
    if (elites < 0 || pool < elites || static_cast<std::size_t>(pool) > population.size() ||
        population.size() > parents.size())
        throw std::invalid_argument("Invalid selection prefixes");
    parents = parents.first(population.size());
    bool changed = false;
    for (std::size_t i = 0; i < population.size(); ++i) {
        auto& p = parents[i];
        p = view(population[i]);
        if (const auto known = feedback(p)) {
            changed |= p.rank != *known;
            p.rank = *known;
        }
    }
    if (!changed) return;

    // A favorable response can promote several equivalent proposals together.
    // Preserve the number of distinct choices in BOTH original prefixes. Do
    // not reserve a place for any particular key or eliminate useful copies.
    const auto unseen = [&](const Parent& p, int end) {
        return std::none_of(parents.begin(), parents.begin() + end,
                            [&](const Parent& earlier) { return earlier.key == p.key; });
    };
    int elite_keys = 0, pool_keys = 0;
    for (int i = 0; i < pool; ++i) {
        if (!unseen(parents[i], i)) continue;
        if (i < elites) ++elite_keys;
        ++pool_keys;
    }
    std::sort(parents.begin(), parents.end());
    int distinct = 0;
    for (int i = 0; i < pool; ++i) {
        if (!unseen(parents[i], i)) {
            const int end = i < elites ? elites : pool;
            const int goal = i < elites ? elite_keys : pool_keys;
            if (end - i > goal - distinct) continue;
            // The original prefix proves an unseen key still exists. Take
            // the highest ranked one without disturbing the other ties.
            const auto next = std::find_if(parents.begin() + i + 1, parents.end(),
                                           [&](const Parent& p) { return unseen(p, i); });
            std::rotate(parents.begin() + i, next, next + 1);
        }
        ++distinct;
    }
}

struct EvolutionSchedule {
    int size;
    int generations;
    int elites;
    int parent_pool;
    int review_generation; // Negative or outside the run disables feedback.
    bool complete;         // Every possibility already fits in the initial population.
};

// The caller supplies a scored initial population. 'rank' prepares the parent
// view, 'review' can deepen the current leaders, and 'breed' returns one
// scored proposal. A deterministic variant may take a slot without drawing
// parents. Evaluate draws explicitly in order when producing a child.
template <class Parent, class Genome, std::size_t Capacity, class Random, class Better,
          class Review, class Rank, class Breed>
void evolve(std::array<Genome, Capacity>& population, EvolutionSchedule plan, Random& random,
            Better better, Review review, Rank rank, Breed breed) {
    if (plan.size < 1 || static_cast<std::size_t>(plan.size) > Capacity || plan.generations < 0 ||
        (!plan.complete && (plan.elites < 0 || plan.elites > plan.parent_pool ||
                            plan.parent_pool < 1 || plan.parent_pool > plan.size)))
        throw std::invalid_argument("Invalid evolution schedule");
    const auto sort = [&] { std::sort(population.begin(), population.begin() + plan.size, better); };
    sort();
    if (plan.complete) {
        if (plan.review_generation >= 0 && plan.review_generation < plan.generations) {
            review();
            sort();
        }
        return;
    }

    std::array<Genome, Capacity> next{};
    std::array<Parent, Capacity> parents;
    const auto active = std::span<const Genome>(population).first(plan.size);
    const auto view = std::span(parents).first(plan.size);
    for (int generation = 0; generation < plan.generations; ++generation) {
        if (generation == plan.review_generation) {
            review();
            sort();
        }
        rank(active, view, plan.elites, plan.parent_pool);
        for (int i = 0; i < plan.elites; ++i) next[i] = *parents[i].genome;
        const auto select = [&]() -> const Genome& {
            const int a = random.next_int(plan.parent_pool);
            const int b = random.next_int(plan.parent_pool);
            return *(parents[a].rank >= parents[b].rank ? parents[a].genome : parents[b].genome);
        };
        for (int i = plan.elites; i < plan.size; ++i) {
            const bool last = generation == plan.generations - 1 && i == plan.size - 1;
            next[i] = breed(*parents[0].genome, last, select);
        }
        std::copy_n(next.begin(), plan.size, population.begin());
        sort();
    }
}

struct RefillCount {
    int kept;
    int added;
};

// Merge equivalent requests after the original admissions. Only duplicates in
// the ordinary prefix fund new comparisons. Optional requests cannot expand
// the budget, even when they duplicate each other or an ordinary admission.
template <class Candidate, std::size_t Capacity, class Key, class Prefer>
RefillCount refill_finalists(std::array<Candidate, Capacity>& finalists, int count, int ordinary,
                             std::span<const Candidate> candidates, Key identify, Prefer prefer) {
    if (ordinary < 0 || count < ordinary || static_cast<std::size_t>(count) > Capacity)
        throw std::invalid_argument("Invalid finalist budget");
    using Identity = std::remove_cvref_t<decltype(identify(finalists[0]))>;
    std::array<Identity, Capacity> keys{};
    int kept = 0, released = 0;
    for (int i = 0; i < count; ++i) {
        const auto key = identify(finalists[i]);
        const auto found = std::find(keys.begin(), keys.begin() + kept, key);
        if (found != keys.begin() + kept) {
            auto& previous = finalists[found - keys.begin()];
            if (prefer(finalists[i], previous)) previous = finalists[i];
            if (i < ordinary) ++released;
            continue;
        }
        keys[kept] = key;
        if (kept != i) finalists[kept] = finalists[i];
        ++kept;
    }
    const int unique = kept;
    for (const auto& candidate : candidates) {
        if (!released || kept >= count) break;
        const auto key = identify(candidate);
        if (std::find(keys.begin(), keys.begin() + kept, key) != keys.begin() + kept) continue;
        keys[kept] = key;
        finalists[kept++] = candidate;
        --released;
    }
    return {kept, kept - unique};
}
// Optional proposals may use only matched, otherwise idle work, after
// original admissions have finished. An invalid trial still spends its slot.
// Keep the incumbent on ties and compare every trial to the same baseline.
template<class Candidate, class Rank, class Next, class Rate>
std::optional<Candidate> review_spares(unsigned saved_first, unsigned saved_extensions,
                                       Rank rank, Next next, Rate rate) {
    std::optional<Candidate> best;
    const unsigned count = std::min(saved_first, saved_extensions);
    for (unsigned i = 0; i < count; ++i) {
        auto trial = next();
        if (!trial) break;
        if (const auto value = rate(*trial); value && *value > rank) {
            rank = *value;
            best = *trial;
        }
    }
    return best;
}

} // namespace ew4::search
