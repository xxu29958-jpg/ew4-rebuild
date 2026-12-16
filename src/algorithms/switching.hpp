#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

namespace ew4::algorithms::switching {

enum class Receipt { applied, duplicate, wrong_order, bad_signal, unsupported };

// One stream per observer, opponent (or dependent coalition) and episode.
// The adapter numbers joint signals in delivery order, starting at 1. It
// supplies normalized likelihoods of observable outcomes given the public
// prefix and executed intervention. No latent state labels enter this API.
// Each channel keeps its original hazard. At a restart a fresh type is
// drawn uniformly, possibly the original type. No heap or random draws.
template<std::size_t Types, std::size_t Channels, std::size_t Outcomes>
class Tracker {
    static_assert(Types && Channels && Outcomes);
public:
    using Row = std::array<double, Outcomes>;
    using Law = std::array<Row, Types>;
    using Mix = std::array<double, Types>;
    using Rates = std::array<double, Channels>;
private:
    static constexpr double absent = -std::numeric_limits<double>::infinity();
    using State = std::array<Mix, Channels>;
    Rates keep_{}, reset_{};
    State log_{};
    Law pending_{};
    Row prediction_{};
    double loss_{};
    std::uint64_t count_{};
    bool waiting_{}, supported_ = true;

    static double plus(double a, double b) {
        if (a == absent) return b;
        if (b == absent) return a;
        return std::max(a, b) + std::log1p(std::exp(-std::abs(a - b)));
    }

    static double logarithm(double x) { return x == 0 ? absent : std::log(x); }
public:
    explicit Tracker(Rates rates) {
        for (std::size_t k = 0; k < Channels; ++k) {
            const double r = rates[k];
            if (!(r >= 0 && r <= 1)) throw std::invalid_argument("restart probability");
            log_[k].fill(-std::log(double(Channels)) - std::log(double(Types)));
            keep_[k] = r == 1 ? absent : std::log1p(-r);
            reset_[k] = logarithm(r) - std::log(double(Types));
        }
    }

    bool supported() const noexcept { return supported_; }
    bool waiting() const noexcept { return waiting_; }
    std::uint64_t count() const noexcept { return count_; }
    double prefix_loss() const noexcept { return loss_; }

    // For decision integration only. Very small masses can round to zero
    // here. Keep all filtering, scoring and support tests in log space.
    std::optional<Mix> prior() const {
        if (!supported_) return {};
        Mix out{};
        for (const auto& row : log_)
            for (std::size_t i = 0; i < Types; ++i) out[i] += std::exp(row[i]);
        return out;
    }

    // Return log probabilities before the next receipt, freeze this table.
    // A delayed signal must be modeled at delivery (including any censoring).
    // An unobserved counterfactual has no receipt. For pure clock progression
    // a certain null result has likelihood 1 under every type.
    std::optional<Row> issue(std::uint64_t id, const Law& law) {
        if (!supported_ || waiting_ || id == 0 || id != count_ + 1) return {};
        Law next;
        Row forecast;
        forecast.fill(absent);
        for (std::size_t i = 0; i < Types; ++i) {
            double sum = 0, mass = absent;
            for (const auto& row : log_) mass = plus(mass, row[i]);
            for (double p : law[i]) {
                if (!(p >= 0 && p <= 1)) return {};
                sum += p;
            }
            if (std::abs(sum - 1) > 1e-12) return {};
            for (std::size_t j = 0; j < Outcomes; ++j) {
                next[i][j] = logarithm(law[i][j]) - std::log(sum);
                forecast[j] = plus(forecast[j], mass + next[i][j]);
            }
        }
        waiting_ = true;
        pending_ = next;
        prediction_ = forecast;
        return forecast;
    }

    Receipt receive(std::uint64_t id, std::size_t signal) {
        if (id && id <= count_) return Receipt::duplicate;
        if (!supported_) return Receipt::unsupported;
        if (!waiting_ || !id || id != count_ + 1) return Receipt::wrong_order;
        if (signal >= Outcomes) return Receipt::bad_signal;
        waiting_ = false;
        const double evidence = prediction_[signal];
        if (!std::isfinite(evidence)) {
            supported_ = false;
            return Receipt::unsupported;
        }
        for (std::size_t k = 0; k < Channels; ++k) {
            auto& row = log_[k];
            double total = absent;
            for (std::size_t i = 0; i < Types; ++i) {
                row[i] += pending_[i][signal] - evidence;
                total = plus(total, row[i]);
            }
            for (auto& entry : row)
                entry = plus(entry + keep_[k], total + reset_[k]);
        }
        ++count_;
        loss_ -= evidence;
        return Receipt::applied;
    }
};

} // namespace ew4::algorithms::switching
