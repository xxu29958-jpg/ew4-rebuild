#include "features.hpp"
#include "journal.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <map>
#include <stdexcept>
#include <tuple>

namespace dispatch {
namespace {
using Trip = std::tuple<int, int, int>;

void collect(const Network& g, Key seed) {
    auto m = begin(g, seed, int(seed & 1));
    math::SplitMix64 explore{math::mix64(seed ^ 0xb270cc2bULL)};
    std::map<Trip, Inputs> pending;
    while (!m.world.market.finished()) {
        const auto v = view(g, m.world);
        const auto& b = v.market;
        const auto pool = offers(g, b);
        std::vector<math::WeightedOption> options;
        for (int i = 0; i < int(pool.size()); ++i)
            options.push_back({i, 1 + quote(g, b, pool[i]).count, true});
        const auto which = math::choose_with_floor(options, 0, [&] { return explore.next(); });
        const auto loads = pool.at(which);
        for (int k = 0; k < fleet; ++k) if (loads[k] >= 0) {
            const Job j = b.jobs[loads[k] % batch];
            const Trip key{b.actor(), k, j.id};
            if (!pending.emplace(key, inputs(g, v, k, j)).second) throw std::logic_error("duplicate feature");
        }
        if (apply(g, m, {v.key, b.turn, b.actor(), loads}) != Status::accepted)
            throw std::logic_error("bad training policy");
    }
    if (pending.size() != m.delivered.size()) throw std::logic_error("missing arrivals");
    const Key final = fingerprint(g, m.world);
    for (const auto& r : m.delivered) {
        const auto& trip = r.trip;
        const Trip key{r.side, r.van, trip.job.id};
        auto x = pending.at(key);
        pending.erase(key);
        const int delay = r.day - trip.start - shifts(g.minutes(trip.at, trip.job.to));
        if (delay < 0 || delay > 3) throw std::logic_error("delay outside support");
        std::cout << g.name << '\t' << g.identity << '\t' << seed << '\t' << r.side << '\t'
                  << r.van << '\t' << trip.job.id;
        for (float a : x) std::cout << '\t' << int(a);
        std::cout << '\t' << int(r.day <= trip.job.due) << '\t' << delay << '\t' << int(r.result)
                  << '\t' << final << '\n';
    }
    if (!pending.empty()) throw std::logic_error("unsettled trips");
}

int count(std::string_view value) {
    int n{};
    const auto [end, err] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (err != std::errc{} || end != value.data() + value.size() || n < 1 || n > 100000)
        throw std::invalid_argument("count must be 1..100000");
    return n;
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    using namespace dispatch;
    if (argc != 3) throw std::invalid_argument("usage: relay_sample networks.txt groups_per_network");
    const auto maps = read_networks(argv[1]);
    const int n = count(argv[2]);
    std::cout << "network\tmap_key\tseed\tside\tvan\tjob";
    for (auto feature : features) std::cout << '\t' << feature;
    std::cout << "\ton_time\textra_shifts\tresult\tfinal\n";
    Key seed = 10000;
    for (auto& g : maps) for (int i = 0; i < n; ++i) collect(g, seed++);
    if (!std::cout) throw std::runtime_error("failed to write samples");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
