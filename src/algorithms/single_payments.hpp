#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace ew4::algorithms {

// One decision owner, one valuation date, one outcome per key. The adapter
// supplies individual, already recognized positive credits (not costs). Only
// remove the provable excess over the greatest possible single payment.
// Keeping the rest is an optimistic relaxation, not a probability estimate.
class SinglePayments {
public:
    struct Claim {
        int key;
        double maximum;
        double credit;
    };

private:
    // Eight is an inline capacity, never a limit on the set of rights.
    std::array<Claim, 8> first_{};
    std::size_t count_ = 0;
    std::vector<Claim> more_;

    static bool merge(Claim& stored, Claim next) {
        if (stored.key != next.key) return false;
        stored.maximum = std::max(stored.maximum, next.maximum);
        stored.credit += next.credit;
        return true;
    }

public:
    void record(Claim claim) {
        if (!(std::isfinite(claim.maximum) && claim.credit >= 0 && claim.credit <= claim.maximum))
            throw std::invalid_argument("credit outside payment range");
        if (claim.credit == 0) return;
        for (std::size_t i = 0; i < count_; ++i)
            if (merge(first_[i], claim)) return;
        if (count_ < first_.size()) {
            first_[count_++] = claim;
            return;
        }
        for (auto& entry : more_)
            if (merge(entry, claim)) return;
        more_.push_back(claim);
    }

    // The caller has already added each credit exactly once to its raw sum.
    // Never change the bit pattern of a sum without an excess.
    double settle(double raw) const noexcept {
        const auto apply = [&](Claim claim) {
            if (claim.credit > claim.maximum) raw -= claim.credit - claim.maximum;
        };
        for (std::size_t i = 0; i < count_; ++i) apply(first_[i]);
        for (const auto& entry : more_) apply(entry);
        return raw;
    }
};

} // namespace ew4::algorithms
