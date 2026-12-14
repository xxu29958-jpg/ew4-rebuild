#include "motion.hpp"
#include "permutation.hpp"
#include "random.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace {

using namespace ew4;

void require(bool ok) {
    if (!ok) throw std::runtime_error("sequence or interpolation mismatch");
}

// Shared loading bay. Only driver 1 can return the key. The two other
// drivers can request it, or choose a different destination.
struct Menu {
    int choices(int) const { return 3; }
    int secondary_choices(int) const { return 2; }
    int groups() const { return 2; }
    int group(int, int k) const { return k - 1; }
    bool urgent(int, int) const { return false; }
    int required(int u, int k) const { return u != 1 && k == 1 ? 9 : -1; }
    int offers(int u, int k) const { return u == 1 && k == 2 ? 9 : -1; }
    bool releases(int u, int k, int r) const { return offers(u, k) == r; }
};

struct Route {
    std::array<int, 3> order, destination, package;
};
auto sequence(auto& r) {
    using Array = std::remove_reference_t<decltype((r.order))>;
    return search::Sequence<Array>{r.order, r.destination, r.package};
}

void schedule() {
    constexpr Route a{{0, 1, 2}, {1, 2, 0}, {0, 1, 0}};
    constexpr Route b{{1, 2, 0}, {2, 0, 1}, {1, 0, 1}};
    algorithms::SplitMix64 rng{19};
    auto c = a;
    search::repair_order(3, sequence(c), Menu{}, 100, rng);
    require(c.order == std::array{1, 0, 2} && c.destination == std::array{1, 2, 1});
    const auto state = rng.state;
    search::repair_order(1, sequence(c), Menu{}, 100, rng);
    require(rng.state == state);
    constexpr search::Recombination rates{45, 61, 27, 34, 80, 50};
    for (int i = 0; i < 4096; ++i) {
        search::recombine<2>(3, sequence(a), sequence(b), sequence(c), Menu{}, rates, rng);
        auto sorted = c.order;
        std::sort(sorted.begin(), sorted.end());
        require(sorted == a.order);
        for (int u : sorted) {
            require(c.destination[u] >= 0 && c.destination[u] < 3);
            require(c.package[u] >= 0 && c.package[u] < 2);
        }
    }
}

struct Point { float x, y; };

void track() {
    constexpr std::array path{Point{0,0}, Point{1,0}, Point{1,1}, Point{1,1}};
    constexpr algorithms::Smoothing smoothing{.25f, 4, .4f, .15f, .6f, .4f, .25f, 3};
    int i = 0;
    algorithms::route_samples(4, 8, smoothing, [&](int k) { return path.at(k); },
        [](int k) { return algorithms::Corner{true, true, k == 2 ? -1 : 0}; },
        [](int k) { return k == 2; }, [&](Point p, float roll) {
            require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(roll));
            if (i == 0) require(p.x == 0 && p.y == 0);
            if (i == 8) require(p.x == .9375f && p.y == .0625f && roll > 0);
            if (i == 16) require(p.x > 1 && roll == 0);
            if (i == 24) require(p.x == 1 && p.y == 1 && roll == 0);
            ++i;
        });
    require(i == 25);
    i = 0;
    algorithms::arc_samples(path[0], path[1], 6, 3, [&](Point p) {
        if (i == 3) require(p.x == .5f && p.y == -3);
        ++i;
    });
    require(i == 7);
}

} // namespace

int main() {
    schedule();
    track();
}
