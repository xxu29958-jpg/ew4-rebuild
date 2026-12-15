// Offline bridge. No game includes. Intervals and grouping come from the caller.
#include "shared_returns.hpp"
#include <iostream>
#include <vector>
#include <stdexcept>
using namespace ew4::search;

namespace {
int next() {
    int x;
    if (!(std::cin >> x)) throw std::runtime_error("truncated input");
    return x;
}

struct Objective {
    int weight, denominator, adjustment, low, high;
    int operator()(RiskPoint p) const {
        if (denominator < 1 || denominator > 1'000'000 || weight < 0 || weight > denominator || high < low)
            throw std::runtime_error("unsupported score");
        const std::int64_t value = std::int64_t{p.mean} * (denominator-weight) + std::int64_t{p.tail} * weight;
        const auto raw = (2*value + (value < 0 ? -denominator : denominator))/(2*denominator);
        return static_cast<int>(std::clamp<std::int64_t>(raw+adjustment,low,high));
    }
};

std::vector<std::size_t> selections() {
    const int count = next();
    if (count <= 0 || count > 64) throw std::runtime_error("invalid conditional set");
    std::vector<std::size_t> s;
    for (int j=0;j<count;++j) s.push_back(static_cast<std::size_t>(next()));
    return s;
}
} // namespace

int main() try {
    std::ios_base::sync_with_stdio(false);
    std::cin.tie(nullptr);
    int n;
    while (std::cin >> n) {
        const int g=next(), m=next(), nq=next(), limit=next();
        if (n<1 || n>64 || g<1 || g>64 || m<1 || m>64 || nq<1 || nq>16384 || limit<0)
            throw std::runtime_error("size");
        std::vector<SharedReturns> forecasts;
        for (int j=0;j<g;++j) {
            std::vector<ObservationRange> bounds;
            for (int t=0;t<n;++t) bounds.push_back({next(),next()});
            forecasts.emplace_back(bounds, static_cast<std::size_t>(limit));
        }
        std::vector<std::size_t> labels;
        std::vector<Objective> objectives;
        for (int i=0;i<m;++i) {
            labels.push_back(static_cast<std::size_t>(next()));
            objectives.push_back({next(),next(),next(),next(),next()});
        }
        auto score = [&](std::size_t j, RiskPoint p) { return objectives.at(j)(p); };
        for (int j=0;j<nq;++j) {
            auto x=selections(), y=selections();
            const auto answer=conditional_gap(forecasts,labels,x,y,score).value();
            const auto& d=answer.difference;
            const auto& support=forecasts.at(labels.at(answer.challenger));
            const auto values=support.realize(d.witness);
            if (!values) throw std::logic_error("unattainable witness");
            std::cout << d.attained << ' ' << d.upper << ' ' << answer.challenger << ' '
                      << support.complete() << ' ' << d.witness.mean << ' ' << d.witness.tail;
            for (int v : *values) std::cout << ' ' << v;
            std::cout << '\n';
        }
    }
    if (!std::cin.eof() || !std::cout) throw std::runtime_error("invalid stream");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
