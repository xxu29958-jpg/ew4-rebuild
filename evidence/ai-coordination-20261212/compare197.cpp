// Validate the exported arithmetic receipts with only the public C++20 search headers.
#include "paired_bounds.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace ew4::search;
using Count = std::int64_t;

void require(bool ok) {
    if (!ok) throw std::logic_error("paired verification");
}

Count score(std::vector<int> xs, Count p, Count q) {
    Count n = static_cast<Count>(xs.size());
    std::sort(xs.begin(), xs.end());
    Count sum = 0, tail = 0;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        sum += xs[i];
        tail += xs[i/4];
    }
    const Count v = (sum/n) * (q-p) + (tail/n) * p;
    return v < 0 ? -((-2*v + q)/(2*q)) : (2*v + q)/(2*q);
}

int main(int argc, char** argv) {
    require(argc > 1);
    for (int file = 1; file < argc; ++file) {
        std::ifstream in(argv[file]);
        require(in.good());
        std::size_t n, count = 0, steps = 0, exact = 0, distinct = 0;
        std::vector<Count> elapsed;
        while (in >> n) {
            int p, q;
            Count adjustment;
            in >> p >> q >> adjustment;
            require(n > 0 && n <= 1'000'000);
            std::vector<PairedColumn> rows(n);
            for (auto& r : rows) in >> r.a.low >> r.a.high >> r.b.low >> r.b.high >> r.delta_low >> r.delta_high;
            for (const bool reverse : {true, false}) {
                Count mean, tail, upper, inner;
                std::size_t length;
                in >> mean >> tail >> upper >> inner >> length;
                require(in.good() && length <= 2*n);
                std::vector<std::pair<int,int>> proof(length);
                for (auto& [t, tau] : proof) in >> t >> tau;
                require(!in.fail());
                const auto start = std::chrono::steady_clock::now();
                const auto r = bound_paired_difference(rows, p, q, reverse).value();
                const auto stop = std::chrono::steady_clock::now();
                elapsed.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count());
                require(r.thresholds == proof && r.mean_numerator == mean && r.tail_numerator == tail);
                require(r.outer == upper && upper >= inner && r.outer >= r.attained && r.witness.size() == n);
                require(check_paired_relaxation(rows, reverse, r.relaxed, proof, mean, tail));
                std::vector<int> a, b;
                for (std::size_t i = 0; i < n; ++i) {
                    const auto [x, y] = r.witness[i];
                    const auto& box = rows[i];
                    require(box.a.low <= x && x <= box.a.high && box.b.low <= y && y <= box.b.high);
                    require(box.delta_low <= Count(x)-y && Count(x)-y <= box.delta_high);
                    a.push_back(x);
                    b.push_back(y);
                }
                require((reverse ? -1 : 1) * (score(a,p,q) - score(b,p,q)) == r.attained);
                steps += length;
                exact += r.exact();
                distinct += r.attained != inner;
            }
            ++count;
        }
        require(in.eof() && count);
        std::sort(elapsed.begin(), elapsed.end());
        std::cout << file << " pairs " << count << " thresholds " << steps << " exact endpoints " << exact
                  << " different feasible scores " << distinct << " us/endpoint p50 p95 max "
                  << static_cast<double>(elapsed[count])/1000 << ' '
                  << static_cast<double>(elapsed[count*19/10])/1000 << ' '
                  << static_cast<double>(elapsed.back())/1000 << '\n';
    }
}
