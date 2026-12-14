#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <utility>

namespace ew4::search {

// Indexed by position for order, by participant for both choices. A parent
// must be a permutation of [0,n) and use the same menus as its offspring.
// 0 is the default choice. Negative indices denote absent resources/groups.
template <class Array>
struct Sequence {
    Array& order;
    Array& primary;
    Array& secondary;
};

struct Recombination {
    int inherit_first, mutate, mutate_secondary, swap_pair, redistribute, promote;
};

template <class Array, class Menu, class Random>
void repair_order(int n, Sequence<Array> plan, const Menu& menu, int promote, Random& rng) {
    assert(n >= 0 && n <= static_cast<int>(plan.order.size()));
    if (n <= 1) return;
    for (int i = 0; i < n; ++i) {
        const int u = plan.order[i];
        const int resource = menu.required(u, plan.primary[u]);
        if (resource < 0) continue;
        for (int j = i + 1; j < n; ++j) {
            const int v = plan.order[j];
            if (menu.releases(v, plan.primary[v], resource)) {
                std::swap(plan.order[i], plan.order[j]);
                break;
            }
        }
    }
    // Prefer the last eligible participant. Rejection still consumes its
    // opportunity, otherwise the probability would depend on menu length.
    for (int i = 0; i < n - 1; ++i) {
        const int u = plan.order[i];
        const int resource = menu.offers(u, plan.primary[u]);
        if (resource < 0) continue;
        bool tried = false;
        for (int j = n - 1; j > i && !tried; --j) {
            const int v = plan.order[j];
            const int count = menu.choices(v);
            for (int a = 1; a < count; ++a) {
                if (menu.required(v, a) != resource) continue;
                if (rng.chance(promote)) plan.primary[v] = static_cast<typename Array::value_type>(a);
                tried = true;
                break;
            }
        }
    }
}

// Order crossover (OX1), paired choice inheritance, mutation and one
// redistribution attempt. Validation of the resulting sequence is separate.
template <std::size_t MaxGroups, class Array, class Menu, class Random>
void recombine(int n, Sequence<const Array> a, Sequence<const Array> b, Sequence<Array> child,
               const Menu& menu, Recombination rates, Random& rng) {
    using Index = typename Array::value_type;
    assert(n >= 0 && n <= static_cast<int>(a.order.size()));
    if (n == 0) return;
    if (n == 1) {
        child.order[0] = 0;
    } else {
        int lo = rng.next_int(n);
        int hi = rng.next_int(n);
        if (lo > hi) std::swap(lo, hi);
        std::array<bool, std::tuple_size_v<Array>> used{};
        for (int i = lo; i <= hi; ++i) {
            child.order[i] = a.order[i];
            used[a.order[i]] = true;
        }
        int write = (hi + 1) % n;
        for (int step = 0; step < n; ++step) {
            const auto u = b.order[(hi + 1 + step) % n];
            if (!used[u]) {
                child.order[write] = u;
                used[u] = true;
                write = (write + 1) % n;
            }
        }
    }
    for (int u = 0; u < n; ++u) {
        const auto& parent = rng.chance(rates.inherit_first) ? a : b;
        child.primary[u] = parent.primary[u];
        child.secondary[u] = parent.secondary[u];
    }
    if (rng.chance(rates.mutate)) {
        const int u = rng.next_int(n);
        const int count = menu.choices(u);
        if (count > 1) child.primary[u] = static_cast<Index>(rng.next_int(count));
        const int secondary = menu.secondary_choices(u);
        if (secondary > 1 && rng.chance(rates.mutate_secondary))
            child.secondary[u] = static_cast<Index>(rng.next_int(secondary));
    }
    if (n >= 2 && rng.chance(rates.swap_pair)) {
        const int i = rng.next_int(n);
        int j = rng.next_int(n - 1);
        if (j >= i) ++j;
        std::swap(child.order[i], child.order[j]);
    }
    const int groups = menu.groups();
    assert(groups >= 0 && groups <= static_cast<int>(MaxGroups));
    if (n >= 2 && groups >= 2 && rng.chance(rates.redistribute)) {
        std::array<int, MaxGroups> hits{};
        for (int u = 0; u < n; ++u) {
            const int g = menu.group(u, child.primary[u]);
            if (g >= 0 && g < groups) ++hits[g];
        }
        for (int u = 0; u < n; ++u) {
            const int g = menu.group(u, child.primary[u]);
            if (g < 0 || g >= groups || hits[g] < 2) continue;
            const int count = menu.choices(u);
            for (int k = 1; k < count; ++k) {
                const int alt = menu.group(u, k);
                if ((alt >= 0 && alt != g) || menu.urgent(u, k)) {
                    child.primary[u] = static_cast<Index>(k);
                    break;
                }
            }
            break;
        }
    }
    repair_order(n, child, menu, rates.promote, rng);
}

} // namespace ew4::search
