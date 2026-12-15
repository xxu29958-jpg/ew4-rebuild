#include "bounded_search.hpp"
#include "random.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace ew4;

void require(bool condition) {
    if (!condition) throw std::runtime_error("sampling or lower-tail contract changed");
}

void draws() {
    algorithms::SplitMix64 rng{0};
    require(rng.next_int(1) == 0 && rng.state == 0);
    require(rng.next() == UINT64_C(0xe220a8397b1dcdaf));
    require(rng.next() == UINT64_C(0x6e789e6aa1b965f4));
    require(rng.state == 2 * algorithms::splitmix_stride);
    algorithms::SplitMix64 replay{rng.state};
    for (int i = 0; i != 256; ++i) {
        const auto before = rng.state;
        rng.mix(i);
        replay.state = algorithms::mix64(algorithms::combine64(before, i));
        require(rng.state == replay.state);
        require(rng.uniform() == static_cast<double>(replay.next() >> 11) * 0x1p-53);
    }

    int calls = 0;
    std::uint64_t ticket = 0;
    const auto draw = [&] { ++calls; return ticket; };
    std::array<algorithms::WeightedOption, 5> options{{
        {2, 1, false}, {3, 0, true}, {4, -1, true}, {5, 0, false}, {6, 0, true}
    }};
    require(algorithms::choose_with_floor(options, 250, draw) == -1 && !calls);
    options[2].weight = 99;
    require(algorithms::choose_with_floor(options, 250, draw) == 4 && !calls);
    options[4].weight = 1;
    for (int f : {0, 1, 80, 249, 250}) {
        const int raised = std::max(1, f / 10);
        for (ticket = 0; ticket < 400; ++ticket) {
            const auto previous = calls;
            const int choice = algorithms::choose_with_floor(options, f, draw);
            require(choice == (ticket % (99 + raised) < 99 ? 4 : 6) && calls == previous + 1);
        }
    }

    const std::array<double, 4> p{0, .25, .375, .375};
    const auto prob = [&](std::size_t i) { return p[i]; };
    const auto uniform = [&] { ++calls; return .25; };
    calls = 0;
    require(algorithms::categorical(p.size(), true, prob, uniform) == 2 && !calls);
    require(algorithms::categorical(p.size(), false, prob, uniform) == 2 && calls == 1);
    require(algorithms::categorical(1, false, prob, uniform) == 0 && calls == 2);
    algorithms::WeightedReservoir mode, sample;
    require(!mode.mode_at_least_absence(1000, 1000));
    require(mode.offer(3, true, uniform) && !mode.offer(3, true, uniform) && calls == 2);
    require(mode.mode_at_least_absence(2, 3) && !mode.mode_at_least_absence(1, 3));
    require(!sample.offer(0, false, uniform) && sample.offer(3, false, uniform));
    require(!sample.offer(1, false, uniform) && sample.offer(2, false, uniform) && calls == 6);
}

void scenario_streams() {
    using Stream = algorithms::ScenarioStream;
    Stream first{0, 1}, second{0, 2};
    require(first.next() == UINT64_C(0x6e789e6aa1b965f4));
    require(first.next() == UINT64_C(0x06c45d188009454f));
    require(second.next() == UINT64_C(0x71022841cec963d9));
    require(second.next() == UINT64_C(0x6cba4f0f2ad10cfe));
    Stream last{UINT64_MAX, Stream::max_number, Stream::capacity - 1};
    require(last.remaining() == 1 && last.next() == UINT64_C(0xa17cdde032a089d0));
    auto rejects = [](auto action) {
        try { action(); } catch (const std::out_of_range&) { return true; }
        return false;
    };
    require(!last.remaining() && rejects([&] { last.uniform(); }) && !last.remaining());
    require(rejects([] { Stream{0, 0}.next(); }));
    require(rejects([] { Stream{0, 0, 1}; }));
    require(rejects([] { Stream{0, Stream::max_number + 1}; }));
    require(rejects([] { Stream{0, UINT64_MAX}; }));
    require(rejects([] { Stream{0, 1, Stream::capacity + 1}; }));
    require(rejects([] { Stream{0, 1, Stream::capacity}.next(); }));

    // A short branch in one candidate must not shift the next shared world.
    for (std::uint64_t number = 1; number <= Stream::max_number; ++number) {
        const auto seed = UINT64_MAX - number;
        Stream all{seed, number};
        const auto skip = number % 13;
        for (std::uint64_t j = 0; j < skip; ++j) all.next();
        Stream resumed{seed, number, skip};
        require(all.uniform() == resumed.uniform() && all.remaining() == Stream::capacity - skip - 1);
    }
}

void edge_adjustments() {
    constexpr int lo = std::numeric_limits<int>::lowest();
    constexpr int hi = std::numeric_limits<int>::max();
    for (double weight : {0., .15, .25, .4, .5, 1.}) {
        const search::RiskAdjustment cost{weight, 3, 0, 18};
        const search::RiskAdjustment benefit{weight, 0, 3, 18};
        const search::RiskAdjustment cancel{weight, 3, 3, 18};
        require(cost.wide_score(lo, lo) == static_cast<std::int64_t>(lo) - 3);
        require(benefit.wide_score(hi, hi) == static_cast<std::int64_t>(hi) + 3);
        require(cost(lo, lo) == lo && cost(lo, lo) <= cost(lo + 3, lo + 3));
        require(benefit(hi, hi) == hi && benefit(hi, hi) >= benefit(hi - 3, hi - 3));
        require(cancel(lo, lo) == lo && cancel(hi, hi) == hi);
        const search::RiskAdjustment large{weight, hi, hi, hi};
        for (int value : {lo, lo + 1, -1, 0, 1, hi - 1, hi}) {
            require(large.wide_score(value, value) == value && large(value, value) == value);
            require(search::summarize_risk({value}, large).total_score == value);
        }
    }
}

void tails() {
    const search::TailPreference preference{.25, .045, .15, .40};
    require(preference.weight(99, 1) == .15 && preference.weight(-99, 1) == .40);
    require(preference.weight(0, 0) == .25);
    algorithms::SplitMix64 rng{456};
    const search::RiskAdjustment adjustment{.25, 7, 25, 18};
    require(search::summarize_risk({}, adjustment).total_score == 0);
    require(adjustment(-10, -12) == 0);
    for (int run = 0; run < 64; ++run) {
        std::vector<search::ReturnSample> links;
        search::IsNode stream;
        std::vector<int> values;
        std::int64_t sum = 0;
        for (int n = 1; n <= 96; ++n) {
            const int value = rng.next_int(4097) - 2048;
            sum += value;
            values.push_back(value);
            search::backpropagate(stream, value, links);
            const auto measured = search::summarize_risk(values, adjustment);
            std::vector<int> sorted(values);
            std::sort(sorted.begin(), sorted.end());
            // Each observation spans four equal parts. The first n parts are the lower quarter.
            std::int64_t integral = 0;
            for (int i = 0; i < n; ++i) integral += sorted[i / 4];
            require(measured.expected_val == sum / n && measured.worst_val == integral / n);
            require(measured.worst_val == search::lower_quartile(stream, links));
            require(measured.total_score == std::lround(.75 * (sum / n) + .25 * (integral / n)) + 11);
        }
    }
}
} // namespace

int main() {
    draws();
    scenario_streams();
    edge_adjustments();
    tails();
    std::cout << "65535 scenario streams, 2000 floor tickets, 6144 paired tail prefixes, discrete draws and replay passed\n";
}
