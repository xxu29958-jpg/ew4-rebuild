#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace ew4::algorithms::matching {

using Value = std::int64_t;
using Row = std::vector<std::int32_t>;

struct Work {
    std::uint64_t bids = 0, displacements = 0, scans = 0;
};

struct Change {
    Value gross = 0;
    int job = -1;
};

// One immutable, fully specified assignment market. Workers can do one
// task each, tasks take at most one worker. Both can be idle for zero.
// Every positive entry denotes an eligible pair's incremental outcome in
// common units. Omit nonpositive entries (including forbidden pairs) with
// zero. Rows are independent workers, not mutually exclusive variants of
// one worker. The buyer must handle fees, mandatory commitments, shared
// capacity, timing and uncertainty outside this restricted objective.
//
// With J jobs and W workers, O(J^2 (J+W)) arithmetic, O(J+W) scratch beyond
// the input matrix. Once cleared, O(J) per new worker including a witness.
// No world simulation or model prediction is invoked by this class.
class Market {
    int workers_ = 0;
    std::vector<int> owners_;
    std::vector<int> next_;
    std::vector<Value> loss_;
    Value value_ = 0;

    // Rectangular shortest augmenting path assignment. Append an idle
    // column per job. Zero entries become unmatched on extraction.
    void clear(std::span<const Row> rows, Work& work) {
        const int n = static_cast<int>(owners_.size());
        const int m = workers_ + n;
        std::vector<Value> u(n+1), v(m+1), slack(m+1);
        std::vector<int> owner(m+1), parent(m+1);
        std::vector<std::uint8_t> fixed(m+1);
        for (int j = 1; j <= n; ++j) {
            owner[0] = j;
            int here = 0;
            std::fill(fixed.begin(), fixed.end(), std::uint8_t{0});
            std::fill(slack.begin(), slack.end(), std::numeric_limits<Value>::max());
            do {
                fixed[here] = 1;
                const int job = owner[here];
                Value step = std::numeric_limits<Value>::max();
                int to = -1;
                for (int k = 1; k <= m; ++k) if (!fixed[k]) {
                    ++work.bids;
                    const Value offer = k <= workers_ ? std::max(0, rows[k-1][job-1]) : 0;
                    const Value diff = -offer - u[job] - v[k];
                    if (diff < slack[k]) {
                        slack[k] = diff;
                        parent[k] = here;
                    }
                    if (slack[k] < step) {
                        step = slack[k];
                        to = k;
                    }
                }
                if (to < 0) throw std::logic_error("missing idle column");
                for (int k = 0; k <= m; ++k) {
                    if (fixed[k]) {
                        u[owner[k]] += step;
                        v[k] -= step;
                    } else slack[k] -= step;
                }
                here = to;
            } while (owner[here]);
            do {
                const int from = parent[here];
                owner[here] = owner[from];
                here = from;
            } while (here);
        }
        for (int k = 1; k <= workers_; ++k) if (owner[k]) {
            const int job = owner[k] - 1;
            const auto offer = rows[k-1][job];
            if (offer <= 0) continue;
            owners_[job] = k-1;
            value_ += offer;
            loss_[job] = offer;
        }
        if (value_ != v[0]) throw std::logic_error("assignment value mismatch");
    }

    // Loss if job j disappears. Its worker may be released or take over
    // k, in which case k's former worker is displaced. An improving cycle
    // would contradict optimality. A shortest chain needs no repeated job.
    // Strict relaxation keeps a zero-cost cycle out of the witness.
    void price(std::span<const Row> rows, Work& work) {
        const auto n = owners_.size();
        if (!n) return;
        for (std::size_t pass = 0; pass < n; ++pass) {
            bool changed = false;
            for (std::size_t j = 0; j < n; ++j) {
                if (owners_[j] < 0) continue;
                const auto& row = rows[owners_[j]];
                for (std::size_t k = 0; k < n; ++k) {
                    ++work.displacements;
                    if (j == k || row[k] <= 0) continue;
                    const Value candidate = Value{row[j]} - row[k] + loss_[k];
                    if (candidate < loss_[j]) {
                        if (candidate < 0) throw std::logic_error("assignment not optimal");
                        loss_[j] = candidate;
                        next_[j] = static_cast<int>(k);
                        changed = true;
                    }
                }
            }
            if (!changed) return;
        }
        throw std::logic_error("negative displacement cycle");
    }

  public:
    Market(std::size_t jobs, std::span<const Row> rows, Work& work) {
        constexpr auto maximum = static_cast<std::size_t>(std::numeric_limits<int>::max() - 1);
        if (jobs > maximum || rows.size() > maximum - jobs)
            throw std::length_error("assignment dimensions");
        for (const auto& row : rows)
            if (row.size() != jobs) throw std::invalid_argument("inconsistent jobs");
        workers_ = static_cast<int>(rows.size());
        owners_.assign(jobs, -1);
        next_.assign(jobs, -1);
        loss_.resize(jobs);
        clear(rows, work);
        price(rows, work);
    }

    Value value() const noexcept { return value_; }
    std::span<const int> owners() const noexcept { return owners_; }
    std::span<const Value> removal_losses() const noexcept { return loss_; }

    // One optional worker against the same base allocation. The caller
    // cannot add independent quotes when admitting several workers.
    Change marginal(std::span<const std::int32_t> row, Work& work) const {
        if (row.size() != owners_.size()) throw std::invalid_argument("inconsistent offer");
        Change best;
        for (std::size_t j = 0; j < row.size(); ++j) {
            ++work.scans;
            const Value increment = row[j] - loss_[j];
            if (increment > best.gross) best = {increment, static_cast<int>(j)};
        }
        return best;
    }

    // The new worker gets index W. Unmatched jobs retain -1.
    std::vector<int> assign(std::span<const std::int32_t> row, Work& work) const {
        auto result = owners_;
        int carry = workers_;
        auto left = result.size();
        for (int j = marginal(row, work).job; j >= 0; j = next_[j]) {
            if (!left--) throw std::logic_error("circular reassignment");
            std::swap(result[j], carry);
        }
        return result;
    }
};

} // namespace ew4::algorithms::matching
