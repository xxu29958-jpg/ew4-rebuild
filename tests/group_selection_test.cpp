// Built with src/search alone. A delivery window competes on priority,
// with a list of acceptable carriers supplied by a separate pricing model.
#include "group_selection.hpp"

#include <stdexcept>
#include <utility>
#include <vector>

namespace {
void check(bool ok) {
    if (!ok) throw std::logic_error("Unexpected grouped choice or work order");
}

struct Draws {
    std::vector<int> calls;
    int draw(int bound) {
        calls.push_back(bound);
        return bound - 1;
    }
};

struct Deliveries {
    using Choice = std::pair<char, int>;
    struct Window {
        char name;
        int priority;
        std::vector<int> prices;
    };
    struct Group {
        int score;
        char window;
        const std::vector<int>* prices;
        std::vector<int> bids;
    };
    static constexpr int tickets_per_option = 3;
    std::vector<Window> windows;
    int credit;
    bool decline = false;
    std::vector<char> seen{}, prepared{};
    std::vector<int> considered{};
    int proposals = 0;

    const auto& sources() const { return windows; }
    std::optional<Group> screen(const Window& w) {
        seen.push_back(w.name);
        if (w.prices.empty()) return {};
        return Group{w.priority, w.name, &w.prices, {}};
    }
    bool prepare(Group& group) {
        prepared.push_back(group.window);
        for (const int price : *group.prices)
            if (price <= credit) group.bids.push_back(price);
        return !group.bids.empty();
    }
    auto& options(Group& group) { return group.bids; }
    bool admit(int price, Draws&) {
        considered.push_back(price);
        return price != 3;
    }
    std::optional<Choice> propose(const Group& group, int price, Draws&) {
        ++proposals;
        if (decline) return {};
        return Choice{group.window, price};
    }
};
} // namespace

int main() {
    const std::vector<Deliveries::Window> windows{
        {'A', 1, {1}}, {'B', 7, {2, 3, 4, 9}}, {'C', 8, {6}}, {'D', 7, {1}}, {'E', 99, {}}};
    Draws rng;
    Deliveries low{windows, 4};
    check(ew4::search::select_group(low, rng) == Deliveries::Choice{'B', 4});
    check(low.seen == std::vector<char>{'A', 'B', 'C', 'D', 'E'});
    check(low.prepared == std::vector<char>{'A', 'B', 'C'});
    check(low.considered == std::vector<int>{2, 3, 4} && rng.calls == std::vector<int>{6});
    Deliveries high{windows, 6};
    check(ew4::search::select_group(high, rng) == Deliveries::Choice{'C', 6});
    check(high.considered == std::vector<int>{6} && rng.calls == std::vector<int>{6, 3});
    Deliveries declined{windows, 6, true};
    check(!ew4::search::select_group(declined, rng) && declined.proposals == 1);
    Deliveries broke{windows, 0};
    check(!ew4::search::select_group(broke, rng) && !broke.proposals && broke.considered.empty());
    Deliveries excluded{{{'X', -2, {3}}}, 4};
    check(!ew4::search::select_group(excluded, rng) && !excluded.proposals);
    check(excluded.considered == std::vector<int>{3} && rng.calls == std::vector<int>{6, 3, 3});
}
