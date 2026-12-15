#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace ew4::search {

inline bool charge_node(int& cursor, int limit, bool* truncated = nullptr) noexcept {
    if (cursor >= limit) {
        if (truncated) *truncated = true;
        return false;
    }
    ++cursor;
    return true;
}

// Negative evidence for one enumeration of an immutable view. Each bit
// adds a mandatory constraint. An empty set stays empty under extra constraints,
// never the reverse. A rejected witness is not an empty set.
//
// Record only after a paid selection found no witness. Capacity affects work,
// never eligibility. If the shared table fills, unrestricted local failures
// still survive until the next source. No state is shared with another draw.
template<std::size_t Shared, std::size_t Local>
class EmptySelections {
    struct Entry {
        std::size_t source;
        int target;
        unsigned required;
    };
    std::array<Entry, Shared> entries_{};
    std::array<int, Local> local_{};
    std::size_t used_ = 0, local_used_ = 0, current_ = 0;
    bool enabled_;

public:
    explicit EmptySelections(bool enabled = true) noexcept : enabled_(enabled) {}

    void begin_source(std::size_t source) noexcept {
        current_ = source;
        local_used_ = 0;
    }

    bool excludes(std::size_t source, int target, unsigned required = 0) const noexcept {
        if (source == current_) {
            for (std::size_t i = 0; i < local_used_; ++i)
                if (local_[i] == target) return true;
        }
        for (std::size_t i = 0; i < used_; ++i) {
            const auto& e = entries_[i];
            if (e.source == source && e.target == target && (e.required & required) == e.required) return true;
        }
        return false;
    }

    void record_empty(std::size_t source, int target, unsigned required = 0) noexcept {
        if (!enabled_) return;
        if (used_ < entries_.size()) entries_[used_++] = {source, target, required};
        else if (source == current_ && required == 0 && local_used_ < local_.size())
            local_[local_used_++] = target;
    }
};

struct CounterValue {
    int pressure;
    int recovery;
};

inline CounterValue counter_value(int base, int after_opponent, int after_reply, bool cap_recovery) noexcept {
    const int pressure = std::max(0, base - after_opponent);
    const int recovery = std::max(0, after_reply - after_opponent);
    return {pressure, cap_recovery ? std::min(pressure, recovery) : recovery};
}

// Half of the remaining effort, rounded up, is available to the opponent.
// Divide remaining work across replies just in time. An adapter can return
// an unmodified baseline at zero cost. Record each reply, keep the first
// minimizer and expose only that response for downstream binding.
template<class Counter, class Opponents, class Reply, class Value, class Observe>
auto minimax_reply(int limit, int& cursor, Counter& binding, Opponents opponents, Reply reply,
                   Value value, Observe observe) {
    auto responses = opponents(cursor + (limit - cursor + 1) / 2, cursor);
    using Response = typename decltype(responses)::value_type;
    std::optional<Response> selected;
    int remaining = static_cast<int>(responses.size());
    int worst = std::numeric_limits<int>::max();
    for (auto& response : responses) {
        const int cap = cursor + (limit - cursor) / remaining;
        --remaining;
        auto counter = reply(response, cap, cursor);
        observe(response, counter);
        const int outcome = value(counter);
        if (!selected || outcome < worst) {
            worst = outcome;
            selected = std::move(response);
            binding = std::move(counter);
        }
    }
    return selected;
}

struct Continuation {
    int response = 0;
    int followup = 0;
    bool has_response = false;
    bool has_followup = false;
    int score = 0;
};

// A decision-local memo for a deterministic response to a settled state.
// The caller fixes the viewpoint, transition and weights for its lifetime.
// Cache only the continuation from zero: two proposals can reach the same
// state with different sunk costs. Preserve the final endpoint as well.
template<class State, class Leaf>
class LastContinuation {
    struct Record {
        State first;
        Leaf leaf;
        Continuation change;
        Record(const State& s, const Leaf& end, Continuation c) : first(s), leaf(end), change(c) {}
    };
    std::optional<Record> last_;
    unsigned complete_reuses_ = 0;
    bool reused_ = false;
public:
    bool reused() const noexcept { return reused_; }
    unsigned complete_reuses() const noexcept { return complete_reuses_; }

    template<class Extend>
    Continuation evaluate(const State& first, Leaf& leaf, int base, Extend extend) {
        reused_ = last_ && last_->first == first;
        if (reused_) {
            leaf = last_->leaf;
            if (last_->change.has_response && last_->change.has_followup) ++complete_reuses_;
        } else {
            const auto change = extend(0);
            last_.emplace(first, leaf, change);
        }
        auto result = last_->change;
        result.score += base;
        return result;
    }
};

// The second phase may have no reply, yet the third phase may still improve
// the first plan. Keep their rounding separate and report the true endpoint.
template<class State, class Opponent, class Followup, class Endpoint>
Continuation extend_horizon(int base, const State& first, bool enabled, double response_weight,
                            double followup_weight, Opponent opponent, Followup followup, Endpoint endpoint) {
    Continuation out;
    out.score = base;
    if (!enabled) {
        endpoint(first, 1);
        return out;
    }
    auto next = first;
    if (auto result = opponent(first, next)) {
        out.has_response = true;
        out.response = *result;
    }
    if (auto result = followup(std::as_const(next))) {
        out.has_followup = true;
        out.followup = *result;
    } else {
        endpoint(next, out.has_response ? 2 : 1);
    }
    out.score += static_cast<int>(std::lround(response_weight * out.response))
               + static_cast<int>(std::lround(followup_weight * out.followup));
    return out;
}

} // namespace ew4::search
