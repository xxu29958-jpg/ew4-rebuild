#pragma once

#include <cfloat>
#include <cmath>
#include <limits>
#include <cstddef>
#include <optional>
#include <utility>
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

    void reset() { complete_ = false; }

    // One section of a paid evaluation. Only the rules can certify that
    // these operands depend solely on an unchanged local input. The
    // running accumulator and every other section belong to the receiver.
    class Block {
        friend class OrderedTerms;
        int id_;
        std::vector<Term> terms_;
        explicit Block(int id) : id_(id) {}
    public:
        int id() const { return id_; }
    };

    std::optional<Block> block(int id) const {
        if (!ordered || !complete_) return std::nullopt;
        std::size_t i = 0;
        while (i < sections_.size() && sections_[i].id != id) ++i;
        if (i == sections_.size()) return std::nullopt;
        for (std::size_t j = i + 1; j < sections_.size(); ++j)
            if (sections_[j].id == id) return std::nullopt;
        const auto end = i + 1 == sections_.size() ? terms_.size() : sections_[i + 1].offset;
        Block result(id);
        result.terms_.assign(terms_.begin() + sections_[i].offset, terms_.begin() + end);
        return result;
    }

    // Reconstruct every prefix as well as the total. A later independent
    // local change can still use substitute() on the reconstructed tape.
    std::optional<double> replay(const Block& fragment, OrderedTerms& out) const {
        if (!ordered || !complete_ || &out == this) return std::nullopt;
        OrderedTerms next;
        next.initial_ = initial_;
        next.sections_.reserve(sections_.size());
        next.terms_.reserve(terms_.size() + fragment.terms_.size());
        bool found = false;
        double value = initial_;
        for (std::size_t i = 0; i < sections_.size(); ++i) {
            const auto& s = sections_[i];
            next.sections_.push_back({s.id, next.terms_.size(), value});
            if (s.id == fragment.id_) {
                if (found) return std::nullopt;
                found = true;
                next.terms_.insert(next.terms_.end(), fragment.terms_.begin(), fragment.terms_.end());
            } else {
                const auto end = i + 1 == sections_.size() ? terms_.size() : sections_[i + 1].offset;
                next.terms_.insert(next.terms_.end(), terms_.begin() + s.offset, terms_.begin() + end);
            }
            for (auto j = next.sections_.back().offset; j < next.terms_.size(); ++j)
                value = next.terms_[j].apply(value);
        }
        if (!found || !std::isfinite(value)) return std::nullopt;
        next.complete_ = true;
        next.final_ = value;
        out = std::move(next);
        return value;
    }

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

// Scoped to one common scenario. Effects are adapter-owned values, not
// whole plans. The adapter certifies a deterministic local transition and
// equality of all its inputs before asking for the receiving score.
// An interrupted plan never provides evidence to a later plan.
template<class Effect>
class LocalTransitions {
    struct Paid {
        Effect effect;
        OrderedTerms::Block block;
    };
    std::vector<Paid> paid_;
    std::size_t committed_ = 0;
    OrderedTerms base_;
    bool open_ = false, keep_ = false;

public:
    // Capture the actual receiver evaluation, without an extra transition.
    // A single-projection round or a first source does not need a base tape.
    OrderedTerms* begin(bool another) {
        if (open_) finish(false);
        open_ = true;
        keep_ = another;
        base_.reset();
        return committed_ ? &base_ : nullptr;
    }

    void finish(bool complete) {
        if (!open_) return;
        if (complete) committed_ = paid_.size();
        else while (paid_.size() > committed_) paid_.pop_back();
        open_ = false;
    }

    template<class Capture>
    void remember(int section, const OrderedTerms& paid, Capture capture) {
        if (!open_ || !keep_) return;
        if (auto part = paid.block(section))
            paid_.push_back({capture(), std::move(*part)});
    }

    // The borrowed effect is valid only until the next mutation. The
    // reconstructed evaluation belongs to the receiver and can outlive us.
    struct Read {
        const Effect& effect;
        double value;
    };

    template<class Match>
    std::optional<Read> recover(int section, Match certified, OrderedTerms& out) const {
        if (!open_) return std::nullopt;
        for (std::size_t i = 0; i < committed_; ++i) {
            const auto& entry = paid_[i];
            if (entry.block.id() != section || !certified(entry.effect)) continue;
            if (auto value = base_.replay(entry.block, out)) return Read{entry.effect, *value};
        }
        return std::nullopt;
    }
};

} // namespace ew4::algorithms
