#include "switching.hpp"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {
using namespace ew4::algorithms::switching;
using Filter = Tracker<3, 3, 2>;

void check(bool ok) {
    if (!ok) throw std::logic_error("switching model");
}

void tests() {
    Filter f({0, .25, 1});
    Filter::Law law{{{1, 0}, {.5, .5}, {0, 1}}};
    auto invalid = law;
    invalid[1] = {.1, .5};
    check(!f.issue(1, invalid));
    invalid[1][0] = std::numeric_limits<double>::quiet_NaN();
    check(!f.issue(1, invalid) && !f.issue(0, law) && !f.issue(2, law));
    auto a = f.prior();
    const auto prediction = f.issue(1, law);
    check(prediction && std::abs(std::exp((*prediction)[0]) - .5) < 1e-12);
    check(!f.issue(2, law) && !f.issue(1, law));
    check(f.receive(1, 2) == Receipt::bad_signal && a == f.prior());
    check(f.receive(2, 0) == Receipt::wrong_order && f.waiting());
    // Even a later change to the caller's table cannot leak into scoring.
    law[0] = {0, 1};
    check(f.receive(1, 0) == Receipt::applied && !f.waiting());
    auto b = f.prior();
    check(b && (*b)[0] > (*b)[1] && (*b)[1] > (*b)[2]);
    check(f.receive(1, 1) == Receipt::duplicate && f.prior() == b);
    Filter::Law hidden{{{1, 0}, {1, 0}, {1, 0}}};
    auto loss = f.prefix_loss();
    check(f.issue(2, hidden).has_value() && f.receive(2, 0) == Receipt::applied);
    check(std::abs(f.prefix_loss() - loss) < 1e-12);
    const auto impossible = f.issue(3, hidden);
    check(impossible && std::isinf((*impossible)[1]) && (*impossible)[1] < 0);
    check(f.receive(3, 1) == Receipt::unsupported && !f.supported());
    check(!f.issue(4, hidden) && !f.prior() && f.count() == 2);

    // A tiny but possible branch must be able to recover after a switch.
    using Static = Tracker<2, 1, 2>;
    Static slow({0});
    const Static::Law tiny{{{1e-100, 1}, {1, 1e-100}}};
    for (unsigned i = 1; i <= 20; ++i) {
        check(slow.issue(i, tiny).has_value());
        check(slow.receive(i, i > 10) == Receipt::applied);
    }
    check(std::abs((*slow.prior())[0] - .5) < 1e-10);
    bool rejected = false;
    try { (void)Static({1.01}); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected);
}

int trace() {
    std::cout << std::setprecision(17);
    unsigned n;
    while (std::cin >> n) {
        if (!n || n > 1000) return 2;
        Filter f({0, .25, 1});
        for (unsigned t = 1; t <= n; ++t) {
            Filter::Law law;
            for (auto& row : law) {
                int p;
                if (!(std::cin >> p) || p < 0 || p > 10) return 2;
                row = {p / 10., (10 - p) / 10.};
            }
            const auto pred = f.issue(t, law);
            check(pred.has_value());
            unsigned signal;
            if (!(std::cin >> signal) || signal > 1) return 2;
            std::cout << (*pred)[0] << ' ' << (*pred)[1];
            const auto status = f.receive(t, signal);
            if (status == Receipt::unsupported) {
                check(t == n);
                std::cout << " stop\n";
            } else {
                check(status == Receipt::applied);
                const auto prior = f.prior();
                std::cout << ' ' << f.prefix_loss();
                for (double x : *prior) std::cout << ' ' << x;
                std::cout << '\n';
            }
        }
    }
    return std::cin.eof() && std::cout ? 0 : 2;
}
} // namespace

int main(int argc, char** argv) {
    tests();
    if (argc == 1) return 0;
    return argc == 2 && std::string_view(argv[1]) == "--trace" ? trace() : 2;
}
