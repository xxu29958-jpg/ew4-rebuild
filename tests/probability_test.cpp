#include "probability.hpp"

#include <iostream>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace {
using namespace ew4::algorithms;
void require(bool b) {
    if (!b) throw std::runtime_error("posterior contract changed");
}
void close(double a, double b) { require(std::abs(a - b) < 1e-12); }

void filtering() {
    const std::array<std::array<double, 3>, 3> transition{{
        {.7, .2, .1}, {0, .2, .8}, {.3, .4, .3}
    }};
    auto prediction = predict_markov(std::array{30, 20, 50}, transition, 100.);
    close(prediction[0], .36);
    close(prediction[1], .30);
    close(prediction[2], .34);
    auto log_post = prediction;
    for (double& x : log_post) x = std::log(x);
    add_marginal_evidence(log_post, {0, 0, 12}, .5);
    auto post = discrete_posterior(log_post, std::log2(3.));
    require(post.valid && post.mode == 2 && post.permille == std::array{214, 179, 607});
    require(post.entropy_milli > 800 && post.entropy_milli < 900);
    post = discrete_posterior(std::array{1e6, 1e6, 1e6}, std::log2(3.));
    require(post.valid && post.mode == 0 && post.permille == std::array{334, 333, 333});
    require(post.entropy_milli == 1000 && binary_entropy_milli(505) == 1000);
    require(binary_entropy_milli(1000) == 0 && binary_entropy_milli(10) == 81);
    const double inf = std::numeric_limits<double>::infinity();
    require(!discrete_posterior(std::array{-inf, -inf}, 1).valid);
    require(!normalize_log_masses({}));
    std::array<double, 2> weights{poisson_log_evidence(0, 2, 0), poisson_log_evidence(0, 2, .5)};
    require(normalize_log_masses(weights));
    close(weights[0], 1.0 / (1 + std::exp(-1.0)));
    close(std::exp(categorical_log_evidence(2, .4)), .16);
    MixtureMoments moments;
    moments.add(.25, 2);
    moments.add(.75, 6);
    close(moments.mean, 5);
    close(moments.variance(), 3);
    require(rounded_stddev(2.99) == 1 && rounded_stddev(3.) == 2);
    close(decay(2, .8), .64);
    close(GaussianKernel(3)(3), std::exp(-.5));
}

void exclusion() {
    NegativeEvidence obs;
    require(!obs.retain(6, true));
    close(obs.presence(.4), 0.);
    require(obs.retain(4, false));
    close(obs.presence(.4), .5);
    using Item = std::pair<int, double>;
    std::vector<Item> items{{7, 2.}, {5, 3.}, {8, 2.}, {4, 3.}};
    auto value = [](Item x) { return x.second; };
    auto key = [](Item x) { return x.first; };
    const auto q = quantize_top<3>(items, 500, value, key);
    require(items.size() == 3 && items[0].first == 4 && items[2].first == 7);
    require(q.units == std::array{187, 188, 125} && !q.residual);
    // Integer mass is conserved, including when the first item alone cannot
    // absorb the overrun. Balanced legacy allocations must stay byte-identical.
    int repaired = 0, unchanged = 0;
    for (int n = 1; n <= 32; ++n) {
        items.clear();
        for (int i = 0; i < n; ++i) items.emplace_back(i, 1.);
        for (int mass = 1; mass <= 1000; ++mass) {
            const auto m = quantize_top<32>(items, mass, value, key);
            require(m.units[0] >= 1 && !m.residual);
            require(std::accumulate(m.units.begin(), m.units.end(), 0) == mass);
            const int step = static_cast<int>(std::lround((1.0 / n) * mass));
            const int head = mass - step * (n - 1);
            if (head > 0) {
                require(m.units[0] == head);
                for (int j = 1; j < n; ++j) require(m.units[j] == step);
                ++unchanged;
            } else {
                ++repaired;
            }
            if (mass >= 150) for (int j = 0; j < n; ++j) require(m.units[j] > 0);
        }
    }
    int preserved_irregular = 0;
    for (int shape = 1; shape <= 32; ++shape) {
        for (int i = 0; i < 32; ++i) items[i] = {i, 1. + ((shape * (i + 3) * 341) % 53)};
        for (int mass = 150; mass <= 1000; ++mass) {
            const auto m = quantize_top<32>(items, mass, value, key);
            require(!m.residual && std::accumulate(m.units.begin(), m.units.end(), 0) == mass);
            double sum = 0;
            for (auto item : items) sum += item.second;
            int available = mass;
            std::array<int, 32> expected{};
            for (std::size_t j = 1; j < 32; ++j) {
                expected[j] = static_cast<int>(std::lround((items[j].second / sum) * mass));
                available -= expected[j];
                require((expected[j] > 0) == (m.units[j] > 0));
            }
            if (available > 0) {
                expected[0] = available;
                require(m.units == expected);
                ++preserved_irregular;
            }
        }
    }
    std::cout << "irregular preserved=" << preserved_irregular << " of " << 32 * 851 << '\n';
    require(unchanged > 0 && repaired > 0);
    std::cout << "preserved=" << unchanged << " corrected=" << repaired << '\n';
}
} // namespace

int main() {
    filtering();
    exclusion();
    std::cout << "Three-state posterior, observation exclusion, bounded support and 59232 mass checks passed\n";
}
