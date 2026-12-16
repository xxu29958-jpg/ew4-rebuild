#include "adversary.hpp"
#include "forecast.hpp"
#include "ordered_terms.hpp"

#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4;
void require(bool ok) {
    if (!ok) throw std::runtime_error("contest or continuation");
}

void single_payments() {
    using Steps = algorithms::OrderedTerms;
    // Three couriers visit outlets. They can each earn transit value, but
    // only one receipt per order is payable on the common settlement date.
    const auto record = [](Steps* tape, int middle, double credit, int end, bool first = true) {
        Steps::Sum s(-2, tape, 3);
        s.begin(11);
        if (first) s.add_claim(100, 10, 8, 2);
        s.begin(12);
        s.add_claim(middle, 10, credit, 1);
        s.begin(13);
        s.add_claim(end, 10, 6, -1);
        return s.finish();
    };
    Steps distinct, joined, changed, rebuilt, next;
    require(record(&distinct, 101, 8, 102) == 22);
    require(record(&joined, 100, 8, 102) == 16);
    require(record(&changed, 103, 3, 100, false) == 7);
    // Equal raw subtotal at the end of section 12, different right.
    require(distinct.substitute(12, joined) == 16);
    require(joined.substitute(12, distinct) == 22);
    require(distinct.replay(*joined.block(12), rebuilt) == 16);
    const double full = record(nullptr, 100, 8, 100);
    require(full == 10 && rebuilt.substitute(13, changed) == full);
    require(rebuilt.replay(*changed.block(13), next) == full);
    require(next.substitute(11, changed) == record(nullptr, 100, 8, 100, false));
    for (int key : {100, 101, 102}) {
        for (int amount = 0; amount <= 10; ++amount) {
            Steps donor;
            record(&donor, key, amount, 100, false);
            const auto correct = record(nullptr, key, amount, 102);
            require(rebuilt.substitute(12, donor) == correct);
            require(distinct.replay(*donor.block(12), next) == correct);
            require(next.substitute(13, changed) == record(nullptr, key, amount, 100));
        }
    }
    // Inline storage must not cap the number of distinct orders.
    Steps::Sum many(0, nullptr, 0);
    for (int j=0; j<81; ++j) many.add_claim(j, 7, 6);
    for (int j=80; j>=0; --j) many.add_claim(j, 9, 8);
    require(many.finish() == 81*9);
    require(many.finish() == 81*9); // Reading a total never bills the cap twice.
    for (double bad : {-1.0, 5.5, std::numeric_limits<double>::quiet_NaN()}) {
        bool caught=false;
        try {
            Steps::Sum empty(0, nullptr, 0);
            empty.add_claim(3, 5, bad);
        } catch (const std::invalid_argument&) { caught=true; }
        require(caught);
    }
}

void component_replay() {
    using Steps = algorithms::OrderedTerms;
    const auto record = [](Steps& p, double initial, double a, double b, bool duplicate = false) {
        Steps::Sum s(initial, &p, 3);
        s.begin(11);
        s += a;
        s.begin(12);
        s += b;
        s.begin(duplicate ? 12 : 13);
        s -= .5;
        return s.finish();
    };
    Steps x, y, no;
    record(x, 1, 0, -.5);
    record(y, 1, .25, -0x1p-54);
    const auto both = x.substitute(12, y);
    // A recombined sum differs from adding a delta after rounding.
    require(both && *both == .5 && std::lround(*both) == 1 && std::lround(.5 - 0x1p-54) == 0);
    require(!x.substitute(12, no) && !x.substitute(99, y));
    record(y, 1, 1, 0, true);
    require(!x.substitute(12, y));
    record(y, 2, 0, 1);
    require(!x.substitute(12, y));
    record(y, 1, -.5, -.5);
    require(std::lround(x.substitute(11, y).value()) == -1);
    Steps::Sum unpaid(1, &y, 1);
    unpaid.begin(11);
    unpaid += 42;
    require(!x.substitute(11, y));

    // The same operands sit on opposite sides of a half point with
    // separate and contracted arithmetic. Follow this build's evaluator.
    volatile double weight = 1 + 0x1p-27, operand = (1 - 0x1p-27) * 0x1p-53;
    double reference = 1 + 0x1p-52;
    reference += weight * operand;
    reference -= .5 + 0x1p-51;
    const auto weighted = [&](Steps& p, double a, double b) {
        Steps::Sum acc(1, &p, 3);
        acc.begin(1);
        acc += a;
        acc.begin(2);
        acc.add_product(weight, b);
        acc.begin(3);
        acc -= .5 + 0x1p-51;
        return acc.finish();
    };
    weighted(x, 0x1p-52, 1);
    weighted(y, 2, operand);
    require(x.substitute(2, y).value() == reference);
    require(weighted(no, 0x1p-52, operand) == reference);
}

void paid_blocks() {
    using Steps = algorithms::OrderedTerms;
    const auto make = [](Steps* tape, double initial, double x, bool extra, bool twice = false) {
        Steps::Sum s(initial, tape, 3);
        s.begin(41);
        s += 1;
        s.begin(42);
        s.add_product(3., x);
        if (extra) s -= 2.5;
        s.begin(twice ? 42 : 43);
        s += 1;
        return s.finish();
    };
    Steps donor, after, untouched;
    make(&donor, 999, 5, true);
    auto patch = donor.block(42);
    require(bool(patch) && !donor.block(50));
    Steps receiver;
    make(&receiver, 13, 1, false);
    const auto exact = make(nullptr, 13, 5, true);
    require(receiver.replay(*patch, after).value() == exact);
    require(!receiver.replay(*patch, receiver));
    make(&donor, 999, 0, true, true);
    require(!donor.block(42) && !donor.replay(*patch, after));
    // Neither a rejected replacement nor changing the first donor
    // may damage the paid result or its later terminal substitution.
    Steps::Sum tail(13, &donor, 3);
    tail.begin(41);
    tail.begin(42);
    tail.begin(43);
    tail += 9;
    tail.finish();
    require(after.substitute(43, donor).value() == exact + 8);
    Steps::Sum incomplete(1, &donor, 1);
    incomplete.begin(42);
    incomplete += 12;
    require(!donor.block(42) && !donor.replay(*patch, after));

    algorithms::LocalTransitions<int> draw;
    const auto same = [](int v) { return v == 7; };
    const auto save = [] { return 7; };
    require(!draw.begin(true));
    draw.remember(42, after, save);
    require(!draw.recover(42, same, untouched));
    draw.finish(false);
    require(!draw.begin(true)); // Discarded source cannot be reused.
    draw.remember(42, after, save);
    draw.finish(true);
    auto* input = draw.begin(false);
    require(input && !draw.recover(42, same, untouched));
    make(input, 4, 1, false);
    require(!draw.recover(42, [](int) { return false; }, untouched));
    require(!draw.recover(41, same, untouched));
    auto r = draw.recover(42, same, untouched);
    require(r && r->effect == 7 && r->value == make(nullptr, 4, 5, true));
    draw.finish(true);
    require(!draw.recover(42, same, untouched));
    require(draw.begin(false) && !draw.recover(42, same, untouched));
    draw.finish(false);
    require(!draw.recover(42, same, untouched));

    // A new prefix cannot be applied to a pre-summed suffix.
    Steps tiny, large;
    make(&large, 0x1p53, 1., true);
    make(&tiny, 0, 0., false);
    require(large.replay(*tiny.block(42), after).value() == 0x1p53);
    Steps::Sum zero(-0., &tiny, 1);
    zero.begin(42);
    zero += -0.;
    zero.finish();
    require(std::signbit(*tiny.replay(*tiny.block(42), after)));
}

void identical_requests() {
    using Checks = search::EmptyRequestSets<int, std::pair<int, int>>;
    const auto loads = [](std::initializer_list<std::pair<int, int>> pairs) {
        return [items = std::vector(pairs)](auto& out) { out = items; };
    };
    Checks trucks;
    int probes = 0;
    require(!trucks.excludes(5, [&](auto&) { ++probes; }) && probes == 0);
    trucks.record_empty(5, loads({{3, 4}, {1, 8}}));
    require(trucks.excludes(5, loads({{1, 8}, {1, 8}, {3, 4}})));
    require(!trucks.excludes(6, loads({{1, 8}, {3, 4}})));
    require(!trucks.excludes(5, loads({{1, 9}, {3, 4}})));
    require(!trucks.excludes(5, loads({{1, 8}})));
    trucks.record_empty(5, loads({{2, 8}}));
    require(!trucks.excludes(5, loads({{1, 8}, {2, 8}, {3, 4}})));
    require(!trucks.excludes(5, loads({})));
    trucks.record_empty(5, loads({}));
    require(trucks.excludes(5, loads({})));
    require(!Checks{}.excludes(5, loads({})));
}

// Two depots, optional cold storage and a lift. A failed price negotiation
// cannot eliminate the truck from a later non-price query.
void available_trucks() {
    using search::EmptySelections;
    struct Truck { std::size_t depot; int day; unsigned features; };
    constexpr std::array fleet{Truck{1, 5, 2}, Truck{0, 6, 1}, Truck{1, 6, 3}};
    int paid = 0;
    bool stopped = false;
    EmptySelections<2, 1> none;
    const auto offer = [&](std::size_t depot, int day, unsigned needs, bool accepts_price, int cap) {
        if (none.excludes(depot, day, needs) || !search::charge_node(paid, cap, &stopped)) return false;
        for (const auto& truck : fleet)
            if (truck.depot == depot && truck.day == day && (truck.features & needs) == needs)
                return accepts_price;
        none.record_empty(depot, day, needs);
        return false;
    };
    none.begin_source(0);
    require(!offer(0, 5, 0, true, 1) && paid == 1);
    require(!offer(0, 5, 3, true, 1) && !stopped);
    require(!offer(1, 5, 1, true, 2) && !offer(1, 5, 3, true, 2) && !stopped);
    require(offer(1, 5, 2, true, 3) && paid == 3);
    require(!offer(0, 6, 1, false, 4) && offer(0, 6, 1, true, 5));
    require(!offer(0, 7, 0, true, 6) && !offer(0, 7, 2, true, 6) && !stopped);
    require(!offer(0, 8, 0, true, 7) && !none.excludes(0, 8));
    none.begin_source(1);
    require(!none.excludes(0, 7) && none.excludes(0, 5) && !none.excludes(1, 5));
    require(offer(1, 6, 3, true, 8) && paid == 8);
    require(!offer(0, 7, 0, true, 8) && stopped);
    EmptySelections<2, 1> fresh;
    require(!fresh.excludes(0, 5));
    EmptySelections<1, 1> disabled(false);
    disabled.record_empty(0, 5);
    require(!disabled.excludes(0, 5));
}

// A refrigerated truck without a lift and a lift truck without cooling.
// Both fail the same route check. Neither filtered scan suffices alone.
void complementary_schedules() {
    using Ledger = search::EmptySelections<1, 1>;
    Ledger none;
    constexpr std::array fleet{1u, 2u};
    const auto inspect = [&](unsigned needs) {
        Ledger::Scan scan(needs);
        int checked = 0;
        for (const unsigned features : fleet)
            if (scan.accepts(3u ^ features)) ++checked;
        require(checked == 1);
        none.record_empty(4, 12, scan);
    };
    inspect(1);
    require(none.excludes(4, 12, 1) && !none.excludes(4, 12, 2) && !none.excludes(4, 12));
    inspect(2); // Upgrade the same slot even when full.
    require(none.excludes(4, 12) && !none.excludes(4, 13) && !none.excludes(5, 12));
    none.begin_source(4);
    Ledger::Scan no_trucks(3);
    none.record_empty(4, 13, no_trucks);
    require(none.excludes(4, 13));
    none.begin_source(5);
    require(!none.excludes(4, 13) && none.excludes(4, 12));

    // Unknown flags may never alias a cheaper query or cause an invalid shift.
    Ledger other;
    Ledger::Scan unknown(7);
    require(!unknown.accepts(5));
    other.record_empty(4, 12, unknown);
    require(!other.excludes(4, 12) && !other.excludes(4, 12, 7));
    using Wide = search::EmptySelections<1, 0, 5>;
    Wide wide;
    Wide::Scan last(16);
    require(!last.accepts(31));
    wide.record_empty(1, 1, last);
    require(!wide.excludes(1, 1) && wide.excludes(1, 1, 1));
}

void feature_transforms() {
    using namespace algorithms;
    const LogContrast empty{0., 0., .25};
    require(empty.log_ratio() == 0. && empty.log_scale(.5) == 0.);
    for (int a = 0; a <= 64; ++a) {
        for (int b = 0; b <= 64; ++b) {
            const LogContrast forward{double(a), double(b), .5}, reverse{double(b), double(a), .5};
            require(std::abs(forward.log_ratio() + reverse.log_ratio()) < 1e-14);
            require(forward.log_scale(7.) == reverse.log_scale(7.));
            const double sum = std::exp(forward.log_scale(7.)) * 7.;
            require(std::abs(sum / (1. + std::exp(reverse.log_ratio())) - .5 - a) < 1e-12);
        }
    }
    require(normalized_entropy(std::array{.25, .25}, .2f, .5) == .2f);
    require(normalized_entropy(std::array{.25, .25}, .2f, 0., .5) == 0.f);
    require(normalized_entropy(std::array{0., 0., 0.}, .45f) == .45f);
    require(normalized_entropy(std::array{1., 1., 1.}, 0.f) == 1.f);
    require(normalized_entropy(std::array{0., 0., 1., 1.}, 0.f) == .5f);
    require(normalized_entropy(std::array{1., 0., 0.}, .25f) == 0.f);
    require(normalized_entropy(std::array{1., 2., 3.}, .25f) ==
            normalized_entropy(std::array{3., 6., 9.}, .25f));
    require(normalized_ratio(-27., 13., -2., 2.) == -2.f);
    require(normalized_ratio(50., 25., 0., 1.25) == 1.25f);
}

void completion() {
    using namespace algorithms;
    constexpr RetentionPolicy contract{.97f, .7f, .27f, .01f, .98f, .14f, .03f, .5f, .5f, .2f, .65f};
    require(!retention(contract, 1, false, false, true, true, false, false, 1).retained);
    require(retention(contract, 0, true, false, true, true, false, false, 1).retained);
    require(!retention(contract, .96f, true, true, true, false, true, false, 1).retained);
    require(retention(contract, .60f, true, true, true, true, false, true, 1).retained);
    require(retention(contract, .01f, true, true, true, true, true, false, .5f).probability == .03f);
    constexpr ProgressPolicy policy{.5f, .3f, .95f, .6f, 1, .5f, 2.f, .5f, .25f};
    const auto fast = forecast_progress(policy, .8f, 1, 4, false, false, 1, 1);
    const auto slow = forecast_progress(policy, .8f, 5, 4, false, false, 1, 1);
    require(fast.achieved && fast.momentum > slow.momentum && fast.probability == slow.probability);
    require(!forecast_progress(policy, .8f, 1, 4, true, true, 1, 1).achieved);
    require(remaining_after_loss(100, .8f, .4f, 1.f) == 60);
    constexpr ContestBand fast_lane{2, 1, .81f, .24f, .3f, .2f, 70, 80};
    constexpr ContestBand fallback{0, 1, .5f, .1f, .4f, .1f, 80, 90};
    const auto q = project_contest(std::array{fast_lane, fallback}, fallback, fast_lane,
                                   20, 7, 4, 5, 3, false);
    require(q.probability == .1f && q.primary_after == 4 && q.other_after == 2);
    const auto value = binary_value(.25, 20, 8);
    require(value == -1);
    double score = 0;
    constexpr RelativeValue metric{1., 3., 1., 10., 4., 10., 2., .5, .5, 2., 5.};
    metric.accumulate(score, 6, 0, 6, 8, 30);
    require(score == 0);
}

void adversary() {
    using namespace search;
    for (int start = 0; start < 96; ++start) {
        int used = start, binding = -1, observed = 0;
        const int opponents = (96 - start + 1) / 2;
        const auto chosen = minimax_reply(96, used, binding,
            [&](int cap, int& cursor) {
                require(cap == start + opponents);
                while (charge_node(cursor, cap)) {}
                return std::vector<int>{3, 9, 2};
            },
            [&](int action, int cap, int& cursor) {
                require(cap == cursor + (96 - cursor) / (3 - observed));
                while (charge_node(cursor, cap)) {}
                return action == 3 ? 2 : 1;
            },
            [](int x) { return x; },
            [&](int, int) { ++observed; });
        require(chosen == 9 && observed == 3 && binding == 1 && used == 96);
        bool partial = false;
        require(!charge_node(used, 96, &partial) && partial && used == 96);
    }
    require(counter_value(15, 10, 20, true).recovery == 5);
    require(counter_value(15, 10, 20, false).recovery == 10);
    for (int mask = 0; mask < 8; ++mask) {
        int settled = 0;
        const int first = 2;
        const auto result = extend_horizon(31, first, (mask & 1) != 0, .5, .25,
            [&](const int& state, int& next) -> std::optional<int> {
                require(mask & 1);
                if (!(mask & 2)) return {};
                next = state + 7;
                return -3;
            },
            [&](int next) -> std::optional<int> {
                require((mask & 1) && next == ((mask & 2) ? 9 : 2));
                if (!(mask & 4)) return {};
                settled = 3;
                return 2;
            },
            [&](int, int depth) { settled = depth; });
        require(result.has_response == ((mask & 3) == 3) && result.has_followup == ((mask & 5) == 5));
        require(result.score == 31 - 2 * result.has_response + result.has_followup);
        require(settled == (result.has_followup ? 3 : result.has_response ? 2 : 1) && first == 2);

        LastContinuation<int, int> memo;
        int calls = 0, leaf = 0;
        const auto price = [&](int state, int cost) {
            leaf = -1;
            return memo.evaluate(state, leaf, cost, [&](int base) {
                ++calls;
                auto out = result;
                out.score = base + (result.score - 31);
                leaf = settled;
                return out;
            });
        };
        require(price(2, 31).score == result.score && calls == 1 && !memo.reused());
        require(price(2, -5).score == result.score - 36 && calls == 1 && memo.reused() && leaf == settled);
        require(memo.complete_reuses() == unsigned(result.has_response && result.has_followup));
        (void)price(3, -5);
        require(calls == 2 && !memo.reused());
        (void)price(2, -5);
        require(calls == 3 && !memo.reused());
    }
}

void wide_returns() {
    const int top = std::numeric_limits<int>::max();
    const int low = std::numeric_limits<int>::lowest();
    const std::int64_t span = static_cast<std::int64_t>(top) - low;
    const auto extreme = search::counter_value(top, low, top, true);
    require(extreme.pressure == span && extreme.recovery == span);
    require(search::counter_value(0, low, top, true).recovery == -std::int64_t{low});
    require(search::counter_value(0, low, top, false).recovery == span);
    require(search::counter_value(low, top, low, true).pressure == 0);

    for (int term : {top, low}) {
        int leaf = -1;
        const auto extend = [&](int base) {
            return search::extend_horizon(base, 7, true, 1., .5,
                [=](int, int& next) { next = 13; return std::optional{term}; },
                [&](int state) { leaf = state; return std::optional{term}; },
                [](int, int) { require(false); });
        };
        search::LastContinuation<int, int> memo;
        const int cost = term == low ? top : low;
        // The intermediate offset is out of range, but the final score fits.
        const auto exact = std::int64_t{term} + (term == low ? low / 2 : top / 2 + 1);
        require(memo.evaluate(7, leaf, 0, extend).score == exact && leaf == 13);
        for (int base : {cost, cost / 2, 0, term}) {
            const auto direct = extend(base);
            leaf = -1;
            const auto cached = memo.evaluate(7, leaf, base, extend);
            require(cached.score == exact + base && cached.score == direct.score);
            require(memo.reused() && leaf == 13 && cached.has_response && cached.has_followup);
        }
    }
    int used = 0, binding = 0;
    const auto reply = search::minimax_reply(top, used, binding, [&](int cap, int&) {
        require(cap == top / 2 + 1);
        return std::vector<int>{1};
    }, [](int r, int, int&) { return r; }, [=](int) { return top; }, [](int, int) {});
    require(reply == 1 && binding == 1);
    for (int sign : {-1, 1}) {
        const auto limit = sign > 0 ? std::numeric_limits<std::int64_t>::max()
                                    : std::numeric_limits<std::int64_t>::lowest();
        bool rejected = false;
        try { (void)search::add_continuation(limit, sign); }
        catch (const std::overflow_error&) { rejected = true; }
        require(rejected);
    }
    for (double weight : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), 0x1p63}) {
        bool rejected = false;
        try { (void)search::weighted_term(weight, 1); }
        catch (const std::overflow_error&) { rejected = true; }
        require(rejected);
    }
}
} // namespace

int main() {
    // A courier can change schedules on a priced corridor. An alias
    // cannot collect new credit. Arriving elsewhere proves no such result.
    using algorithms::revision;
    using algorithms::Revision;
    using Job = std::array<int, 3>; // Driver, delivery day, units.
    constexpr Job paid{7, 2, 3};
    static_assert(revision(12, 12, paid, paid) == Revision::unchanged);
    static_assert(revision(12, 13, paid, paid) == Revision::unbound);
    static_assert(revision(12, 13, paid, Job{8, 1, 5}) == Revision::unbound);
    static_assert(revision(12, 12, paid, Job{8, 2, 3}) == Revision::changed);
    static_assert(revision(12, 12, paid, Job{7, 3, 3}) == Revision::changed);
    static_assert(revision(12, 12, paid, Job{7, 2, 2}) == Revision::changed);
    single_payments();
    component_replay();
    paid_blocks();
    feature_transforms();
    completion();
    adversary();
    wide_returns();
    identical_requests();
    available_trucks();
    complementary_schedules();
    std::cout << "96 residual budgets, 8 continuation masks and alternative costs passed\n";
}
