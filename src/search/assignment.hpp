#pragma once

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <utility>
#include <vector>

namespace ew4::search {

// The supplied key must describe every binding that matters in this immutable
// context. A producer may validate or score, but cannot draw randomness, spend
// search budget or change the key. External input still needs its own validation.
template<class Candidate, class Index, class Key, class Produce>
bool insert_on_demand(std::vector<Candidate>& pool, Index& slots, Key&& key, Produce produce) {
    auto [it, inserted] = slots.try_emplace(std::forward<Key>(key), pool.size());
    if (!inserted && pool[it->second].feasible) return false;
    try {
        auto&& plan = produce();
        if (!inserted) {
            if (!plan.feasible) return false;
            auto& existing = pool[it->second];
            plan.id = existing.id;
            existing = std::move(plan);
        } else {
            plan.id = static_cast<int>(pool.size());
            pool.push_back(std::move(plan));
        }
        return true;
    } catch (...) {
        if (inserted) slots.erase(it);
        throw;
    }
}

template<class Candidate, class Index, class Signature>
bool insert_unique(std::vector<Candidate>& pool, Index& slots, Candidate&& plan, Signature signature) {
    return insert_on_demand(pool, slots, signature(plan), [&]() -> Candidate&& { return std::move(plan); });
}

// The ordinary stage bounds rejected and usable rows separately. Widening
// starts at the actual prefix, including any optional offers already admitted.
// Replacing a rejected row consumes a usable slot without increasing row count.
class AdmissionLimit {
public:
    static AdmissionLimit ordinary(int width, bool reclaim) {
        return {static_cast<std::size_t>(std::max(0, width)), 0, 0, reclaim, false};
    }

    static AdmissionLimit widening(int nodes, std::size_t rows, std::size_t usable, bool reclaim) {
        const auto width = static_cast<std::size_t>(std::sqrt(std::max(0, nodes)) / 2);
        return {width, rows, usable, reclaim, true};
    }

    bool full(std::size_t rows, std::size_t usable) const {
        if (!reclaim_) return rows - first_ >= width_;
        if (usable - prior_ >= width_) return true;
        return widening_ ? rows - first_ >= 2 * width_ : rows - usable >= width_;
    }

private:
    AdmissionLimit(std::size_t width, std::size_t first, std::size_t prior, bool reclaim, bool widen)
        : width_(width), first_(first), prior_(prior), reclaim_(reclaim), widening_(widen) {}
    std::size_t width_, first_, prior_;
    bool reclaim_, widening_;
};

struct ProbeLimits {
    std::size_t width;
    std::size_t minimum;
    std::size_t per_slot;
    std::size_t exhaustion_factor;
    int unreachable;
};

struct ProbeReport {
    std::size_t considered = 0;
    std::size_t skipped_by_bound = 0;
    std::size_t additional = 0;
    std::size_t selected = 0;
    std::size_t deferred = 0;
};

// Rank by descending priority then ascending lower bound and identity.
// Stop once lower-priority entries cannot displace the admitted prefix.
// ETA resolves ties within each group. The optional second pass can recover
// only probes that a *sound* distance bound certifies impossible. It never
// reorders the prefix and the caller decides when to claim its results.
template<class Pool, class Adapter>
ProbeReport assign_reachable(const Pool& pool, std::size_t limit, ProbeLimits policy, Adapter& adapter) {
    using Item = typename Pool::value_type;
    using Ranked = std::pair<const Item*, int>;
    ProbeReport report;
    const std::size_t width = std::min(limit, policy.width);
    if (!width) return report;
    std::vector<const Item*> candidates;
    candidates.reserve(pool.size());
    for (const auto& item : pool) if (adapter.eligible(item)) candidates.push_back(&item);
    const auto earlier = [&](const Ranked& a, const Ranked& b) {
        const auto pa = adapter.priority(*a.first);
        const auto pb = adapter.priority(*b.first);
        if (pa != pb) return pa > pb;
        if (a.second != b.second) return a.second < b.second;
        return adapter.tie_key(*a.first) < adapter.tie_key(*b.first);
    };
    std::sort(candidates.begin(), candidates.end(), [&](const Item* a, const Item* b) {
        return earlier({a, 0}, {b, 0});
    });
    std::vector<Ranked> ranked;
    const auto evaluate = [&](const Item* item) {
        int eta = adapter.arrival(*item);
        if (eta < policy.unreachable) ranked.emplace_back(item, eta);
    };
    const auto probes = std::max(width * policy.per_slot, policy.minimum);
    const auto cap = probes * policy.exhaustion_factor;
    for (const auto* item : candidates) {
        if (ranked.size() >= width &&
            (adapter.priority(*item) < adapter.priority(*ranked[width - 1].first) || report.considered >= probes))
            break;
        if (report.considered >= cap) break;
        ++report.considered;
        evaluate(item);
    }
    const auto original = ranked.size();
    if (report.considered == cap && cap < candidates.size() && original < width && adapter.allow_recovery()) {
        for (std::size_t i = 0; i < cap; ++i) report.skipped_by_bound += adapter.excluded(*candidates[i]);
        for (std::size_t i = cap; i < candidates.size() && report.additional < report.skipped_by_bound &&
             ranked.size() < width; ++i) {
            auto* item = candidates[i];
            if (adapter.excluded(*item)) continue;
            ++report.additional;
            if (adapter.recheck(*item)) evaluate(item);
        }
    }
    auto split = ranked.begin() + static_cast<std::ptrdiff_t>(original);
    std::sort(ranked.begin(), split, earlier);
    std::sort(split, ranked.end(), earlier);
    for (auto it = ranked.begin(); it != split && report.selected < limit; ++it) {
        adapter.select(*it->first);
        ++report.selected;
    }
    for (auto it = split; it != ranked.end(); ++it) {
        adapter.defer(*it->first);
        ++report.deferred;
    }
    return report;
}

template<class Extra, class Used, class Match, class Accept>
void claim_matching(const Extra& extras, Used& reserved, std::size_t limit, Match matches, Accept accept) {
    for (const auto& item : extras) {
        if (reserved.size() >= limit) break;
        if (matches(item) && reserved.insert(item.id).second) accept(item.id);
    }
}

} // namespace ew4::search
