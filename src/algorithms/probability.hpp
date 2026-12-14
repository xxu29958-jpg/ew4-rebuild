#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ew4::algorithms {

inline double decay(int age, double retention) noexcept {
    double factor = 1.0;
    for (int i = 0; i < age; ++i) factor *= retention;
    return factor;
}

// Unnormalized Gaussian over distance. Keep the multiply order stable for cutoffs.
struct GaussianKernel {
    double precision;
    explicit GaussianKernel(double sigma) : precision(1.0 / (2.0 * sigma * sigma)) {}
    double operator()(double distance) const { return std::exp(-(distance * distance) * precision); }
};

// Likelihoods omit only terms constant across the hypotheses being compared.
inline double poisson_log_evidence(double count, double rate, double exposure) {
    return count * std::log(rate) - rate * exposure;
}

inline double categorical_log_evidence(double count, double likelihood) {
    return count * std::log(likelihood);
}

// Input is a nonempty finite range of log masses. Returns false for an empty
// or impossible distribution. The maximum is subtracted before exponentiation.
inline bool normalize_log_masses(std::span<double> log_masses) {
    if (log_masses.empty()) return false;
    const double peak = *std::max_element(log_masses.begin(), log_masses.end());
    if (!std::isfinite(peak)) return false;
    double total = 0.0;
    for (auto& x : log_masses) total += (x = std::exp(x - peak));
    if (!std::isfinite(total)) return false;
    for (auto& x : log_masses) x /= total;
    return true;
}

template<std::size_t N, class Stored>
std::array<double, N> predict_markov(const std::array<Stored, N>& prior,
                                     const std::array<std::array<double, N>, N>& transition, double scale) {
    std::array<double, N> prediction{};
    for (std::size_t from = 0; from < N; ++from) {
        const double p = static_cast<double>(prior[from]) / scale;
        for (std::size_t to = 0; to < N; ++to) prediction[to] += p * transition[from][to];
    }
    return prediction;
}

template<std::size_t N>
void add_marginal_evidence(std::array<double, N>& log_mass, const std::array<double, N>& support, double floor) {
    double total = 0;
    for (double p : support) total += p;
    if (total > 0) {
        for (std::size_t i = 0; i < N; ++i) log_mass[i] += std::log(floor + support[i] / total);
    }
}

template<std::size_t N>
struct DiscretePosterior {
    std::array<int, N> permille{};
    std::size_t mode = 0;
    int entropy_milli = 0;
    bool valid = false;
};

// Small state spaces. Round each marginal, keep the first modal tie and put
// rounding residue there. Entropy is computed before integer quantization.
template<std::size_t N>
DiscretePosterior<N> discrete_posterior(std::array<double, N> log_masses, double max_entropy_bits) {
    static_assert(N > 1);
    DiscretePosterior<N> out;
    if (!(max_entropy_bits > 0) || !normalize_log_masses(log_masses)) return out;
    int total = 0;
    double bits = 0.0;
    for (std::size_t i = 0; i < N; ++i) {
        const double p = log_masses[i];
        out.permille[i] = static_cast<int>(std::lround(p * 1000.0));
        total += out.permille[i];
        if (out.permille[i] > out.permille[out.mode]) out.mode = i;
        if (p > 1e-9) bits -= p * std::log2(p);
    }
    out.permille[out.mode] += 1000 - total;
    out.entropy_milli = std::clamp(static_cast<int>(std::lround((bits / max_entropy_bits) * 1000.0)), 0, 1000);
    out.valid = out.permille[out.mode] >= 0;
    return out;
}

struct MixtureMoments {
    double mean = 0;
    double second = 0;
    void add(double probability, double value) noexcept {
        mean += probability * value;
        second += probability * value * value;
    }
    double variance() const noexcept { return std::max(0.0, second - mean * mean); }
};

// Exact negative observations eliminate support before *any* top-k pruning.
// The alternative (absence) keeps mass proportional to the full prior.
struct NegativeEvidence {
    double prior = 0;
    double remaining = 0;
    bool retain(double mass, bool excluded) noexcept {
        prior += mass;
        if (excluded) return false;
        remaining += mass;
        return true;
    }
    double presence(double absence_odds) const noexcept {
        const double absent = absence_odds * prior;
        const double norm = absent + remaining;
        return norm > 1e-12 && remaining > 1e-12 ? 1.0 - absent / norm : 0.0;
    }
};

// In-place ranking, bounded storage, no per-item allocations. For positive
// mass the leading item retains at least one unit, including near a rounding tie.
// Nonempty support and positive mass guarantee a zero residual.
template<std::size_t K>
struct SparseMass {
    std::array<int, K> units{};
    int residual = 0;
};

template<std::size_t K, class Item, class Weight, class Key>
SparseMass<K> quantize_top(std::vector<Item>& items, int mass, Weight weight, Key key) {
    static_assert(K > 0);
    std::sort(items.begin(), items.end(), [&](const Item& a, const Item& b) {
        if (weight(a) != weight(b)) return weight(a) > weight(b);
        return key(a) < key(b);
    });
    if (items.size() > K) items.resize(K);
    SparseMass<K> out;
    out.residual = mass;
    if (items.empty() || mass <= 0) return out;
    double kept = 0;
    for (const auto& item : items) kept += weight(item);
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto units = static_cast<int>(std::lround((weight(items[i]) / std::max(1e-12, kept)) * mass));
        out.units[i] = std::max(i == 0 ? 1 : 0, units);
        out.residual -= out.units[i];
    }
    const int correction = std::max(1 - out.units.front(), out.residual);
    out.units.front() += correction;
    out.residual -= correction;
    // Most inputs finish here. If the leading item could not absorb the
    // correction, keep all positive items when possible. Consume the remaining
    // overrun in the same priority order without changing the selected support.
    for (std::size_t i = 1; i < items.size() && out.residual < 0; ++i) {
        const int take = std::min(std::max(0, out.units[i] - 1), -out.residual);
        out.units[i] -= take;
        out.residual += take;
    }
    // Only possible with fewer units of mass than positive entries.
    for (auto i = items.size(); i > 1 && out.residual < 0; --i) {
        if (out.units[i - 1] > 0) {
            --out.units[i - 1];
            ++out.residual;
        }
    }
    return out;
}

inline int rounded_stddev(double variance) noexcept {
    constexpr int limit = std::numeric_limits<int>::max();
    if (!(variance > 0)) return 0;
    if (variance >= static_cast<double>(limit) * static_cast<double>(limit)) return limit;
    const auto truncated = static_cast<std::uint64_t>(variance);
    return static_cast<int>(std::llround(std::sqrt(static_cast<double>(truncated))));
}

// Nearest percent bin, Shannon entropy in thousandths of a bit.
inline constexpr std::array<std::int16_t, 101> binary_entropy_table{
    0,    81,   141,  194,  242,  286,  327,  366,  402,  436,
    469,  500,  529,  557,  584,  610,  634,  658,  680,  701,
    722,  741,  760,  778,  795,  811,  827,  841,  855,  869,
    881,  893,  904,  915,  925,  934,  943,  951,  958,  965,
    971,  977,  981,  986,  990,  993,  995,  997,  999,  1000,
    1000, 1000, 999,  997,  995,  993,  990,  986,  981,  977,
    971,  965,  958,  951,  943,  934,  925,  915,  904,  893,
    881,  869,  855,  841,  827,  811,  795,  778,  760,  741,
    722,  701,  680,  658,  634,  610,  584,  557,  529,  500,
    469,  436,  402,  366,  327,  286,  242,  194,  141,  81,   0
};

inline constexpr int binary_entropy_milli(int prob_permille) {
    const int idx = std::clamp((prob_permille + 5) / 10, 0, 100);
    return binary_entropy_table[static_cast<std::size_t>(idx)];
}

} // namespace ew4::algorithms
