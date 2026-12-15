// Independent risk and prefix check. Read complete plans and their six joint
// payoffs, never any private state, market implementation or Python scores.
#include "conditional_changes.hpp"
#include "risk.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {
using Table = ew4::search::CompletionTable<6, int>;
using Path = std::array<int, 6>;

bool can_ignore(int first, int second) {
    // -1 means that this public message never occurs for the offer.
    return first == -1 || second == -1 || first == second;
}

int read_number() {
    int x = 0;
    if (!(std::cin >> x)) throw std::runtime_error("incomplete batch");
    return x;
}

void process(int batch, int count) {
    if (count < 1 || count > 5 * 81) throw std::runtime_error("bad support");
    std::vector<Table::Row> restricted, full;
    std::set<Path> distinct;
    std::set<Table::Filter> prefixes;
    for (int slot = 0; slot < count; ++slot) {
        Path path{};
        for (int& x : path) x = read_number();
        if (!distinct.insert(path).second) throw std::runtime_error("duplicate policy");
        std::vector<int> net(6);
        for (int& x : net) x = read_number();
        const auto risk = ew4::search::summarize_risk(net, {0.25, 0, 0, 0});
        full.push_back({slot, path, risk.total_score});
        if (can_ignore(path[2], path[3]) && can_ignore(path[4], path[5]))
            restricted.push_back(full.back());
        Table::Filter filter{};
        for (std::size_t i = 0; i < path.size(); ++i) {
            prefixes.insert(filter);
            filter[i] = path[i];
        }
    }
    // A batch is one fixed prior, view, rule and objective. Only the subset
    // of usable policies changes. Both snapshots expire before the next batch.
    const Table blind(batch, std::move(restricted));
    const Table aware(batch, std::move(full));
    int covered = 0, additions = 0;
    for (const auto& filter : prefixes) {
        const auto axis = std::find(filter.begin(), filter.end(), std::nullopt) - filter.begin();
        const auto update = blind.compare(aware, filter, static_cast<std::size_t>(axis));
        if (update.propagated() != update.parent.delta()) throw std::runtime_error("propagation mismatch");
        if (update.parent.before.value) ++covered;
        else ++additions;
    }
    std::cout << covered << ' ' << additions;
    for (const auto* set : {&blind, &aware}) {
        const auto best = set->best();
        std::cout << ' ' << best.value.value() << ' ' << best.winners.size();
        for (int slot : best.winners) std::cout << ' ' << slot;
    }
    std::cout << '\n';
}
} // namespace

int main() {
    try {
        int count = 0, batch = 0;
        while (std::cin >> count) process(batch++, count);
        if (!std::cin.eof() || batch == 0) throw std::runtime_error("bad input");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
