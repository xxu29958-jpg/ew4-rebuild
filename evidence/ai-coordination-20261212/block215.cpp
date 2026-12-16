// Deterministic differential, also built with the Android NDK.
// Input is one unsigned seed per line. The observer never chooses a plan.
#include "ordered_terms.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using Tape = ew4::algorithms::OrderedTerms;
void check(bool ok) { if (!ok) throw std::logic_error("mismatch"); }

bool same(double a, double b) {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}
struct Op { unsigned kind; double a, b; };
using Series = std::vector<Op>;
struct Work {
    int key;
    Series steps;
};
using Program = std::vector<Work>;

double fresh(const Program& code, double basis, Tape* record) {
    Tape::Sum fold(basis, record, code.size());
    for (const auto& chunk : code) {
        fold.begin(chunk.key);
        for (const auto& s : chunk.steps) {
            if (s.kind == 0) fold += s.a;
            else if (s.kind == 1) fold -= s.a;
            else fold.add_product(s.a, s.b);
        }
    }
    return fold.finish();
}

void challenge(std::uint32_t seed) {
    std::mt19937 gen(seed);
    auto scalar = [&]() {
        const auto r = gen();
        if (r % 8 == 0) return r % 16 ? 0. : -0.;
        if (r % 8 == 1) return r % 16 == 1 ? 0x1p53 : -0x1p53;
        if (r % 8 == 2) return (r % 16 == 2 ? -1 : 1) * std::numeric_limits<double>::denorm_min();
        return std::ldexp(double(r) - 0x1p31, int(gen()%161)-110);
    };
    auto series = [&]() {
        Series result;
        for (unsigned n = gen()%13; n; --n) result.push_back({unsigned(gen()%3),scalar(),scalar()});
        return result;
    };
    const int n = int(gen()%10) + 2;
    const auto i = gen()%n, j = (i + 1 + gen()%(n-1))%n;
    Program a;
    for (int k=0; k<n; ++k) a.push_back({k,series()});
    std::shuffle(a.begin(),a.end(),gen);
    const int key = a[i].key;
    auto b = a;
    for (auto& s : b) s.steps = series();
    auto altered = a;
    altered[i].steps = b[i].steps;
    std::shuffle(b.begin(),b.end(),gen);
    const double base = scalar();
    Tape receiver, donor, rebuilt;
    fresh(a,base,&receiver);
    fresh(b,scalar(),&donor);
    const auto effect = donor.block(key);
    check(effect.has_value() && !donor.block(n));
    const auto value = receiver.replay(*effect,rebuilt);
    check(value && same(*value,fresh(altered,base,nullptr)));
    auto suffix = altered;
    for (auto& s : suffix) s.steps = series();
    Tape terminal;
    fresh(suffix,base,&terminal);
    altered[j].steps = suffix[j].steps;
    const auto leaf = rebuilt.substitute(a[j].key,terminal);
    check(leaf && same(*leaf,fresh(altered,base,nullptr)));
    // Alias, ambiguous, missing, unfinished and non-finite.
    check(!receiver.replay(*effect,receiver));
    auto ambiguous = a;
    ambiguous[j].key = key;
    fresh(ambiguous,base,&donor);
    check(!donor.block(key) && !donor.replay(*effect,rebuilt));
    ambiguous[i].key = ambiguous[j].key = n;
    fresh(ambiguous,base,&donor);
    check(!donor.replay(*effect,rebuilt));
    Tape::Sum torn(base,&donor,1);
    torn.begin(key);
    check(!donor.block(key) && !donor.replay(*effect,rebuilt));
    torn += std::numeric_limits<double>::infinity();
    torn.finish();
    check(!donor.block(key) && !donor.replay(*effect,rebuilt));
    check(same(rebuilt.substitute(a[j].key,terminal).value(),*leaf));
    // Discard an unpaid rewrite with the very same key (no stale base).
    ew4::algorithms::LocalTransitions<int> ledger;
    fresh(b,0,&donor);
    check(!ledger.begin(true));
    ledger.remember(key,donor,[] {return 11;});
    ledger.finish(true);
    fresh(a,base,ledger.begin(true));
    ledger.remember(key,receiver,[] {return 12;});
    ledger.finish(false);
    auto* context = ledger.begin(false);
    check(context && !ledger.recover(key,[](int){return true;},rebuilt));
    fresh(a,base,context);
    check(!ledger.recover(key,[](int k){return k==12;},rebuilt));
    auto hit = ledger.recover(key,[](int k){return k==11;},rebuilt);
    check(hit && same(hit->value,*value));
    ledger.finish(true);
}
} // namespace

int main() try {
    if (!Tape::ordered) return 2;
    std::uint32_t seed;
    std::size_t n = 0;
    while (std::cin >> seed) {
        challenge(seed);
        ++n;
    }
    if (!std::cin.eof() || !n) return 3;
    std::cout << n << " exact evaluations and terminal replacements passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
