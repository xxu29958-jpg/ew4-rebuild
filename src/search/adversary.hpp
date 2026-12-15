#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ew4::search {

inline bool charge_node(int& cursor, int limit, bool* truncated = nullptr) noexcept {
    if (cursor >= limit) {
        if (truncated) *truncated = true;
        return false;
    }
    ++cursor;
    return true;
}

// One immutable decision view. Enumerate the complete set of deterministic
// requests the selector would make if each request failed. A change in
// eligibility is OK only when it leaves that exact set unchanged. No
// assumption that a union or a partial match has also been evaluated.
template<class Group, class Request>
class EmptyRequestSets {
    struct Entry {
        Group group;
        std::vector<Request> requests;
    };
    std::vector<Entry> paid_;
    std::vector<Request> current_;

    template<class Enumerate>
    bool lookup(const Group& group, Enumerate enumerate, bool record) {
        const auto first = std::find_if(paid_.begin(), paid_.end(),
                                        [&](const auto& p) { return p.group == group; });
        if (!record && first == paid_.end()) return false;
        current_.clear();
        enumerate(current_);
        std::sort(current_.begin(), current_.end());
        current_.erase(std::unique(current_.begin(), current_.end()), current_.end());
        for (auto it = first; it != paid_.end(); ++it)
            if (it->group == group && it->requests == current_) return true;
        if (record) paid_.push_back({group, current_});
        return false;
    }

public:
    template<class Enumerate>
    bool excludes(const Group& group, Enumerate enumerate) {
        return lookup(group, enumerate, false);
    }

    // Only after a paid, exhaustive failure. The enumeration itself
    // must not run a transition, query the oracle or advance a draw.
    template<class Enumerate>
    void record_empty(const Group& group, Enumerate enumerate) {
        lookup(group, enumerate, true);
    }
};

// Negative evidence for one enumeration of an immutable view. A class is
// the set of cheap predicates an object FAILS. A request accepts any class
// disjoint from its requirements. Keep one bit per class (at most one word).
// Keys are meaningful only within the same view, rules and expensive test.
template<std::size_t Shared, std::size_t Local, unsigned Predicates = 2>
class EmptySelections {
    static_assert(Predicates > 0 && Predicates <= 5);
    static constexpr unsigned classes = 1u << Predicates;
    static_assert(classes <= std::numeric_limits<unsigned>::digits);
    static constexpr auto matches = [] {
        std::array<unsigned, classes> result{};
        for (unsigned need = 0; need < classes; ++need)
            for (unsigned failed = 0; failed < classes; ++failed)
                if (!(failed & need)) result[need] |= 1u << failed;
        return result;
    }();

    struct Entry {
        std::size_t source;
        int target;
        unsigned ruled_out;
    };
    std::array<Entry, Shared> entries_{};
    std::array<int, Local> local_{};
    std::size_t used_ = 0, local_used_ = 0, current_ = 0;
    bool enabled_;

    void remember(std::size_t source, int target, unsigned proof) noexcept {
        if (!enabled_ || !proof) return;
        for (std::size_t i = 0; i < used_; ++i) {
            auto& e = entries_[i];
            if (e.source == source && e.target == target) {
                e.ruled_out |= proof;
                return;
            }
        }
        if (used_ < entries_.size()) entries_[used_++] = {source, target, proof};
        else if (source == current_ && proof == matches[0] && local_used_ < local_.size())
            local_[local_used_++] = target;
    }

public:
    // Optional finer evidence. Test every eligible object once, supplying
    // ALL its failed predicates, including ones this request does not need.
    // Only skipped classes can still contain a witness after a complete miss.
    class Scan {
        unsigned required_, skipped_ = 0;
        friend class EmptySelections;
    public:
        explicit Scan(unsigned required) noexcept : required_(required) {}
        bool accepts(unsigned failed) noexcept {
            if (failed >= classes || required_ >= classes) skipped_ = matches[0];
            if (!(failed & required_)) return true;
            if (failed < classes) skipped_ |= 1u << failed;
            return false;
        }
    };

    explicit EmptySelections(bool enabled = true) noexcept : enabled_(enabled) {}

    bool empty() const noexcept { return used_ == 0 && local_used_ == 0; }

    void begin_source(std::size_t source) noexcept {
        current_ = source;
        local_used_ = 0;
    }

    bool excludes(std::size_t source, int target, unsigned required = 0) const noexcept {
        if (required >= classes) return false;
        if (source == current_) {
            for (std::size_t i = 0; i < local_used_; ++i)
                if (local_[i] == target) return true;
        }
        const auto need = matches[required];
        for (std::size_t i = 0; i < used_; ++i) {
            const auto& e = entries_[i];
            if (e.source == source && e.target == target && (e.ruled_out & need) == need) return true;
        }
        return false;
    }

    // Record only after a PAID selection found no witness. A post-selection
    // refusal, an interrupted check or a partial list proves no such thing.
    void record_empty(std::size_t source, int target, unsigned required = 0) noexcept {
        if (required < classes) remember(source, target, matches[required]);
    }

    void record_empty(std::size_t source, int target, const Scan& scan) noexcept {
        if (scan.required_ < classes) remember(source, target, matches[0] & ~scan.skipped_);
    }
};

// The two scores fit individually even when their difference does not.
inline constexpr std::int64_t score_drop(int before, int after) noexcept {
    return std::max<std::int64_t>(0, std::int64_t{before} - after);
}

struct CounterValue {
    std::int64_t pressure;
    std::int64_t recovery;
};

inline CounterValue counter_value(int base, int after_opponent, int after_reply, bool cap_recovery) noexcept {
    const auto pressure = score_drop(base, after_opponent);
    const auto recovery = score_drop(after_reply, after_opponent);
    return {pressure, cap_recovery ? std::min(pressure, recovery) : recovery};
}

// Half of the remaining effort, rounded up, is available to the opponent.
// Divide remaining work across replies just in time. An adapter can return
// an unmodified baseline at zero cost. Record each reply, keep the first
// minimizer and expose only that response for downstream binding.
template<class Counter, class Opponents, class Reply, class Value, class Observe>
auto minimax_reply(int limit, int& cursor, Counter& binding, Opponents opponents, Reply reply,
                   Value value, Observe observe) {
    const int available = limit - cursor;
    auto responses = opponents(cursor + available / 2 + available % 2, cursor);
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
    // Keep a continuation from zero exact even if adding a proposal's own
    // cost will bring it back inside the published score range.
    std::int64_t score = 0;
};

inline std::int64_t add_continuation(std::int64_t a, std::int64_t b) {
    if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<std::int64_t>::lowest() - b))
        throw std::overflow_error("Continuation score out of range");
    return a + b;
}

inline std::int64_t weighted_term(double weight, int value) {
    const double term = weight * value;
    if (!(term >= -0x1p63 && term < 0x1p63))
        throw std::overflow_error("Invalid weighted continuation");
    return std::llround(term);
}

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
        result.score = add_continuation(result.score, base);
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
    const auto delta = add_continuation(weighted_term(response_weight, out.response),
                                        weighted_term(followup_weight, out.followup));
    out.score = add_continuation(delta, base);
    return out;
}

} // namespace ew4::search
