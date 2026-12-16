#pragma once

#include "risk.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

namespace ew4::search {

// One complete finite experiment after a specified first action. Empirical
// atoms have equal mass. A column is a named *executable rule*, e.g. choose
// the first visible legal bid. It need not name the same concrete order in
// different observations. A null payoff certifies infeasibility, never a
// missing simulation. The adapter must verify all entries and guarantees
// that decisions in different information classes can be freely combined.
// Do not use for coupled reservations, hidden histories or censored rows.
struct RecourseRow {
    std::uint64_t atom, signal;
    std::vector<std::optional<int>> payoff;
};

struct RecourseResult {
    std::vector<std::uint64_t> signals;
    std::vector<std::vector<std::size_t>> winners; // One column per encountered signal.
    std::optional<int> value;  // Best witnessed score, including all charged costs once.
    std::optional<int> upper;  // Clairvoyant relaxation only until certified.
    std::size_t evaluated{};
    bool complete{}; // Includes tie identities. Empty and complete means infeasible.
};

// Arithmetic only. Each full policy is scored once using the native
// integer objective, with no per-group rounding or recursive risk score.
// Refining signal labels increases freedom only if the new information is
// actually available and the same outcome columns are retained.
inline RecourseResult recourse(const std::vector<RecourseRow>& rows, const RiskAdjustment& risk,
                               std::size_t max_policies) {
    if (rows.empty() || rows.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        rows.front().payoff.empty() || !std::isfinite(risk.tail_weight) ||
        risk.tail_weight < 0 || risk.tail_weight > 1)
        throw std::invalid_argument("invalid support or risk");
    RecourseResult result;
    std::set<std::uint64_t> atoms;
    std::map<std::uint64_t, std::size_t> slots;
    std::vector<std::size_t> place;
    std::vector<std::vector<std::size_t>> menus;
    std::vector<int> optimistic;
    const auto n = rows.front().payoff.size();
    for (const auto& row : rows) {
        if (!atoms.insert(row.atom).second || row.payoff.size() != n)
            throw std::invalid_argument("repeated atom or missing column");
        const auto [it, fresh] = slots.try_emplace(row.signal, slots.size());
        if (fresh) {
            result.signals.push_back(row.signal);
            auto& actions = menus.emplace_back();
            for (std::size_t j = 0; j < n; ++j) actions.push_back(j);
        }
        const auto slot = it->second;
        place.push_back(slot);
        std::erase_if(menus[slot], [&](std::size_t j) { return !row.payoff[j]; });
        optimistic.push_back(std::max_element(row.payoff.begin(), row.payoff.end())->value_or(0));
    }
    if (std::any_of(menus.begin(), menus.end(), [](const auto& m) { return m.empty(); })) {
        result.complete = true;
        return result;
    }
    // The tail cannot exceed the mean. Use the optimistic mean for
    // both endpoints so the bound also covers floating-point rounding
    // when distinct integer component pairs straddle a half unit.
    const int high = summarize_risk(std::move(optimistic), risk).expected_val;
    result.upper = risk(high, high);
    // Mixed-radix traversal avoids overflowing the product of menu sizes.
    std::vector<std::size_t> cursor(menus.size()), policy(menus.size());
    while (result.evaluated < max_policies) {
        for (std::size_t j = 0; j < menus.size(); ++j) policy[j] = menus[j][cursor[j]];
        std::vector<int> totals;
        totals.reserve(rows.size());
        for (std::size_t i = 0; i < rows.size(); ++i)
            totals.push_back(*rows[i].payoff[policy[place[i]]]);
        const int score = summarize_risk(std::move(totals), risk).total_score;
        ++result.evaluated;
        if (!result.value || score > *result.value) {
            result.value = score;
            result.winners.clear();
        }
        if (score == *result.value) result.winners.push_back(policy);
        std::size_t j = menus.size();
        while (j > 0) {
            --j;
            if (++cursor[j] < menus[j].size()) break;
            cursor[j] = 0;
        }
        if (j == 0 && !cursor[0]) {
            result.upper = result.value;
            result.complete = true;
            break;
        }
    }
    return result;
}

} // namespace ew4::search
