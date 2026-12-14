// Standalone comparison against a product of likelihoods in probability space.
#include "mixture.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
namespace mix = ew4::algorithms::mixture;
struct Sample {
    int id;
    std::array<double, 4> portions{}, hidden{};
    double marginal = 0;
    double coverage = 0;
};
using Batch = std::array<Sample, 3>;

auto project(Sample& r) { return mix::Row<4>{r.portions, r.hidden, r.marginal, r.coverage}; }

void check(bool valid) {
    if (!valid) throw std::logic_error("conditional mixture mismatch");
}
void close(double a, double b) { check(std::abs(a - b) < 5e-13); }

void product() {
    Batch rows{{{0}, {1}, {2}}};
    for (int key = 0; key < 4096; ++key) {
        for (auto& r : rows) r.coverage = ((key >> (r.id * 2)) & 3) / 3.;
        const std::size_t n = 1 + ((key >> 6) & 3);
        const auto weights = [](const Sample& r, std::size_t h) {
            const bool priority = r.id == int(h);
            return mix::Component{priority ? 7. : 1., priority ? .8 : .1};
        };
        const auto prior = [](std::size_t, mix::Totals s) { return .2 + .5 * s.prior / s.rows; };
        const auto evidence = [key](const Sample& r, std::size_t h, double share, double coverage, mix::LogMass& log) {
            const int seen = (key >> (9 + r.id)) & 1;
            log.poisson(seen, 1. + 2. * share, coverage);
            log.categorical((key >> 8) & 1, r.id == int(h) ? .6 : .3);
        };
        const auto p = mix::infer<4>(n, 31., rows, project, weights, prior, evidence);
        check(p.has_value());
        std::array<long double, 4> reference{};
        long double sum = 0;
        for (std::size_t h = 0; h < n; ++h) {
            auto& a = reference[h];
            a = .2L + .5L * (h < 3 ? 1.L : .3L) / 3;
            for (const auto& r : rows) {
                const double share = (r.id == int(h) ? 7. : 1.) / (h < 3 ? 9. : 3.);
                close(r.portions[h], share);
                close(r.hidden[h], 31. * share * (1. - r.coverage));
                const long double rate = 1.L + 2.L * share;
                a *= std::exp(-rate * r.coverage);
                if ((key >> (9 + r.id)) & 1) a *= rate;
                if ((key >> 8) & 1) a *= r.id == int(h) ? .6L : .3L;
            }
            sum += a;
        }
        double total = 0;
        for (const auto& r : rows) {
            double marginal = 0;
            for (std::size_t h = 0; h < 4; ++h) {
                close((*p)[h], static_cast<double>(reference[h] / sum));
                marginal += r.portions[h] * (*p)[h];
                if (h >= n) check(!r.portions[h] && !r.hidden[h]);
            }
            close(marginal, r.marginal);
            total += marginal;
        }
        close(total, 1.);
    }
}

void limits() {
    Batch rows{{{0}, {1}, {2}}};
    const double bad = std::numeric_limits<double>::quiet_NaN();
    auto run = [&](std::size_t n, double mass, double weight, double prob) {
        return mix::infer<4>(n, 1., rows, project,
            [&](const Sample&, std::size_t h) { return mix::Component{h ? weight : 1., 0}; },
            [&](std::size_t h, mix::Totals) { return h ? mass : 1.; },
            [&](const Sample&, std::size_t, double, double, mix::LogMass& log) {
                log.categorical(1., prob);
                log.poisson(0., 1e6, 1.); // Underflows in probability space.
            });
    };
    check(!run(0, 1., 1., 1.) && !run(5, 1., 1., 1.));
    check(!run(2, 1., 0., 1.) && !run(2, -1., 1., 1.) && !run(2, 1., -1., 1.));
    check(!run(2, bad, 1., 1.) && !run(2, 1., bad, 1.) && !run(2, 1., 1., bad));
    check(!run(2, 1., 1., 0.) && !run(2, 1., 1., 1.1));
    rows[1].coverage = 1.02;
    check(!run(2, 1., 1., 1.));
    rows[1].coverage = 0;
    const auto p = run(2, 0., 0., 1.);
    check(p && (*p)[0] == 1. && (*p)[1] == 0.);
    const auto balanced = run(2, 1., 1., 1.);
    check(balanced && (*balanced)[0] == .5 && (*balanced)[1] == .5);
    mix::LogMass log(1.);
    log.categorical(0., 0.);
    check(log.value() == 0.);
    log.poisson(-1., 2., 0.);
    check(std::isnan(log.value()));
}
} // namespace

int main() try {
    product();
    limits();
    std::cout << "4096 conditional distributions, zero support and invalid evidence passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
