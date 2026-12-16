// Independent of either rule adapter. One request stream per line.
// Read capacity, request triplets (identity, proof key, ordinary),
// prior refills, paid pairs (proof key, full), shallow offers and incumbent score.
#include "deferred_reviews.hpp"

#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <stdexcept>

namespace {
struct Proposal {
    int key, id, rank, tie, valid, result;
};
template<class... Args> void read(std::istream& in, Args&... args) {
    if (!(in >> ... >> args)) throw std::runtime_error("missing item");
}
void run(std::istream& in) {
    int bound, requests, refills, receipts, offers, incumbent;
    read(in, bound, requests, refills, receipts, offers, incumbent);
    ew4::search::DeferredReviews<int, Proposal, 33> pending(bound);
    for (int i = 0; i < offers; ++i) {
        Proposal p{};
        read(in, p.key, p.id, p.rank, p.tie, p.valid, p.result);
        pending.consider(p.key, p, [](const auto& a, const auto& b) {
            return (a.rank != b.rank) ? a.rank > b.rank : a.tie < b.tie;
        });
    }
    for (int i = 0; i < requests; ++i) {
        int id, key, ordinary;
        read(in, id, key, ordinary);
        pending.request(id, key, ordinary != 0);
    }
    for (int i = 0; i < refills; ++i) {
        int key;
        read(in, key);
        pending.refill(key);
    }
    for (int i = 0; i < receipts; ++i) {
        int key, full;
        read(in, key, full);
        pending.paid(key, full != 0);
    }
    if (!(in >> std::ws).eof()) throw std::runtime_error("unexpected item");
    std::ostringstream trace;
    auto rate = [&](const Proposal& p) -> std::optional<int> {
        trace << ' ' << p.id;
        if (p.valid) return p.result;
        return {};
    };
    const auto candidate = pending.finish(incumbent, rate);
    const auto first = trace.str();
    if (pending.finish(-1, rate) || trace.str() != first) throw std::logic_error("duplicate pass");
    std::cout << (candidate ? candidate->id : -1) << first << '\n';
}
} // namespace
int main() try {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        run(input);
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
