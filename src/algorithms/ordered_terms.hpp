#pragma once

#include <cfloat>
#include <cmath>
#include <limits>
#include <cstddef>
#include <optional>
#include <vector>

namespace ew4::algorithms {

// The adapter certifies independent local effects within ONE immutable draw.
// Preserve the actual operands, not rounded totals or per-block differences.
// An operand must not depend on the running sum or on a mutable other block.
class OrderedTerms {
    struct Section {
        int id;
        std::size_t offset;
        double prefix;
    };
    std::vector<Section> sections_;
    struct Term {
        double weight, operand;
        // Keep the original expression on each target. In particular, an
        // Android multiply-add cannot be replaced by a rounded product.
        double apply(double prefix) const { return prefix + weight * operand; }
    };
    std::vector<Term> terms_;
    double final_ = 0, initial_ = 0;
    bool complete_ = false;

public:
#if defined(__FAST_MATH__) || defined(_M_FP_FAST)
    static constexpr bool ordered = false;
#else
    static constexpr bool ordered = std::numeric_limits<double>::is_iec559 && FLT_EVAL_METHOD == 0;
#endif

    class Sum {
        double value_;
        OrderedTerms* tape_;

    public:
        Sum(double initial, OrderedTerms* tape, std::size_t sections) : value_(initial), tape_(tape) {
            if (!tape) return;
            tape->complete_ = false;
            tape->initial_ = initial;
            tape->sections_.clear();
            tape->terms_.clear();
            tape->sections_.reserve(sections);
            tape->terms_.reserve(sections * 20);
        }
        void begin(int id) {
            if (tape_) tape_->sections_.push_back({id, tape_->terms_.size(), value_});
        }
        void operator+=(double term) {
            value_ += term;
            if (tape_) tape_->terms_.push_back({1.0, term});
        }
        void operator-=(double term) {
            value_ -= term;
            if (tape_) tape_->terms_.push_back({1.0, -term});
        }
        void add_product(double weight, double operand) {
            const Term term{weight, operand};
            value_ = term.apply(value_);
            if (tape_) tape_->terms_.push_back(term);
        }
        double finish() {
            if (tape_) tape_->final_ = value_;
            if (tape_) tape_->complete_ = std::isfinite(value_) && !tape_->sections_.empty() &&
                                         tape_->sections_.front().offset == 0;
            tape_ = nullptr;
            return value_;
        }
    };

    // Substitute just the requested block. Do not re-associate additions:
    // a different prefix can change a tie even before the final integer cast.
    std::optional<double> substitute(int id, const OrderedTerms& donor) const {
        if (!ordered || !complete_ || !donor.complete_ || initial_ != donor.initial_ ||
            std::signbit(initial_) != std::signbit(donor.initial_) ||
            sections_.size() != donor.sections_.size()) return std::nullopt;
        std::size_t selected = sections_.size();
        for (std::size_t i = 0; i < sections_.size(); ++i) {
            if (sections_[i].id != donor.sections_[i].id) return std::nullopt;
            if (sections_[i].id == id) {
                if (selected != sections_.size()) return std::nullopt;
                selected = i;
            }
        }
        if (selected == sections_.size()) return std::nullopt;
        const auto end = [&](const OrderedTerms& source) {
            return selected + 1 == source.sections_.size() ? source.terms_.size() : source.sections_[selected + 1].offset;
        };
        double value = sections_[selected].prefix;
        for (std::size_t i = donor.sections_[selected].offset; i < end(donor); ++i) value = donor.terms_[i].apply(value);
        if (selected + 1 < sections_.size()) {
            const double old = sections_[selected + 1].prefix;
            if (old == value && std::signbit(old) == std::signbit(value)) return final_;
        }
        for (std::size_t i = end(*this); i < terms_.size(); ++i) value = terms_[i].apply(value);
        return std::isfinite(value) ? std::optional{value} : std::nullopt;
    }
};

} // namespace ew4::algorithms
