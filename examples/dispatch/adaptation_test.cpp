// Two public response models. Predict an observable spending record before
// it arrives; never give the planner the rival's strategy or private view.
// Test both keeping and erasing additional history on the same paid panel.
#include "comparison_test.hpp"
#include "forward.hpp"
#include "switching.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <tuple>

namespace dispatch {
namespace {
using comparison::check;
using Filter = math::switching::Tracker<2, 3, 3>;
using Charge = std::pair<int, int>;
constexpr int scenarios = 3;
static_assert((ordinary_width + 1) * scenarios * 3 <= limit);

template<class... T>
void record(const char* type, T... fields) {
    std::cout << type;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}

struct Replies {
    std::array<Manifest, 2> action{idle, idle};
    std::array<Charge, 2> bill{};
    int quotes{};
    Filter::Law law() const {
        if (bill[0] == bill[1]) return {{{1, 0, 0}, {1, 0, 0}}};
        return {{{.9, .1, 0}, {.1, .9, 0}}};
    }
    int signal(Charge receipt) const {
        return receipt == bill[0] ? 0 : receipt == bill[1] ? 1 : 2;
    }
};

// Quotes, deadlines, posted jobs and current first bids are public. One
// hypothesis avoids races, the other takes the highest nominal margin,
// even on contested routes. These are alternative policies under test.
Replies responses(const Network& g, const Market& b) {
    static_assert(fleet == 3);
    check(b.turn % 2 == 1, "not a reply");
    Replies r;
    std::array<int, 2> best{};
    std::array<bool, batch> taken{};
    for (const auto& v : b.firms[1 - b.actor()].vans)
        if (v.start == b.day) taken.at(v.job.id % batch) = true;
    for (int i = -1; i < batch; ++i) for (int j = -1; j < batch; ++j) for (int k = -1; k < batch; ++k) {
        const auto job = [&](int t) { return t < 0 ? -1 : b.jobs[t].id; };
        const Manifest m{job(i), job(j), job(k)};
        ++r.quotes;
        const auto bill = quote(g, b, m);
        if (bill.status != Status::accepted) continue;
        int net = -bill.cost;
        bool contested = false;
        for (int id : m) if (id >= 0) {
            net += b.jobs[id % batch].fare;
            contested |= taken[id % batch];
        }
        for (int t = int(contested); t < 2; ++t) if (net > best[t]) {
            best[t] = net;
            r.action[t] = m;
            r.bill[t] = {bill.cost, bill.count};
        }
    }
    return r;
}

struct Option {
    Manifest order;
    Replies replies;
    std::array<std::array<int, 2>, scenarios> outcomes{};
    double score(double p, const Policy& policy) const {
        // Mix executable outcomes first. Split an atom at the lower
        // quartile; do not average two separately optimized policies.
        std::array<std::pair<int, double>, 2*scenarios> atoms;
        int k = 0;
        for (auto draw : outcomes) for (int t : {0, 1})
            atoms[k++] = {draw[t], (t ? 1-p : p)/scenarios};
        std::sort(atoms.begin(), atoms.end());
        double mean = 0, tail = 0, left = .25;
        for (auto [value, mass] : atoms) {
            mean += value*mass;
            const auto used = std::min(mass, left);
            tail += value*used;
            left -= used;
        }
        return ((100-policy.tail)*mean + 4*policy.tail*tail)/100;
    }
};

struct Panel {
    std::vector<Option> menu;
    Cost cost{};
    int quotes{}, unique{}, separated{};
    Policy policy{};
    const Option& choose(double p) const {
        auto best = menu.begin();
        double value = best->score(p, policy);
        for (auto it = best+1; it != menu.end(); ++it) {
            double next = it->score(p, policy);
            if (next > value + 1e-9) {
                best = it;
                value = next;
            }
        }
        return *best;
    }
};

Panel prepare(const Network& g, const View& v) {
    check(v.market.turn % 2 == 0 && consistent(g, v), "wrong view");
    Panel p;
    forward::Model model{g, v, p.policy, p.cost, {}};
    const auto offers = generate(model.prepare(v), p.cost);
    check(!offers.empty() && offers.size() <= ordinary_width+1, "coverage");
    for (const auto& offer : offers) {
        check(model.legal(offer), "proposal");
        Option option{offer.loads, {}, {}};
        for (int d = 0; d < scenarios; ++d) {
            auto step = model.transition(model.draw(v, d+1), option.order);
            if (!d) {
                option.replies = responses(g, step.world.market);
                p.quotes += option.replies.quotes;
                p.unique += option.replies.action[0] != option.replies.action[1];
                p.separated += option.replies.bill[0] != option.replies.bill[1];
            }
            auto& values = option.outcomes[d];
            const auto& choices = option.replies.action;
            values[0] = model.transition(step.world, choices[0]).value;
            values[1] = choices[0] == choices[1] ? values[0] : model.transition(step.world, choices[1]).value;
        }
        p.menu.push_back(option);
    }
    check(p.cost.simulated == scenarios*(2*int(p.menu.size()) + p.unique) && p.cost.simulated <= limit, "budget");
    return p;
}

double probability(const Filter& f) {
    if (auto mix = f.prior()) return std::clamp(.9*(*mix)[0] + .1*(*mix)[1], 0., 1.);
    return .5;
}

void execute(const Network& g, World& w, Manifest selected) {
    const auto v = view(g, w);
    check(submit(g, w, {v.key, v.market.turn, v.market.actor(), selected}) == Status::accepted, "command");
    check(audit(w.market).empty(), "accounting");
}

struct Rival {
    // Opponent-private policy. The fourth tries to exploit public
    // repetition. The fifth uses the existing planner out of model.
    int profile;
    math::SplitMix64 rng;
    int count0{}, count1{};
    int moves{};
    int quotes{};

    Manifest act(const Network& g, const View& v) {
        if (profile == 4) {
            const auto d = decide(g, v, Policy{});
            reconcile(d);
            check(d.nodes_evaluated <= limit, "rival cost");
            moves += d.nodes_evaluated;
            return d.order().loads;
        }
        bool race = profile == 1;
        if (profile == 2) race = v.market.day >= days/2;
        if (profile == 3) race = count0 > count1;
        const auto r = responses(g, v.market);
        quotes += r.quotes;
        return r.action[int(rng.chance(race ? 90 : 10))];
    }
    void observe(int signal) {
        count0 += signal == 0;
        count1 += signal == 1;
    }
};

struct Tape {
    World w;
    Filter changing{{0, .25, 1}}, fixed{{0, 0, 0}};
    Rival rival;
    int chooser{}, index{};
    int bills{}, quotes{}, steps{};
    void run(const Network& g, unsigned modes) const {
        const auto id = w.market.day+1;
        const auto before = fingerprint(g, w);
        const auto perspective = view(g, w);
        using Clock = std::chrono::steady_clock;
        auto time = Clock::now();
        const auto p = prepare(g, perspective);
        const double forecast = probability(changing);
        const double slow = probability(fixed);
        const auto& erased = p.choose(.5);
        const auto& learned = p.choose(forecast);
        const auto& steady = p.choose(slow);
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-time).count();
        check(before == fingerprint(g, w), "changed world");
        record("P", index, rival.profile, modes, id, p.menu.size(), p.unique, p.separated,
               p.cost.simulated, p.cost.predictions, p.cost.preparations, p.quotes, us, forecast, slow,
               encode(erased.order), encode(learned.order), encode(steady.order), int(changing.supported()));
        // Fork only at the first difference. The panels on the common
        // prefix are literally shared, including all numbered worlds.
        for (const auto& choice : p.menu) {
            const unsigned branch = modes & (unsigned(&choice == &erased)
                | (unsigned(&choice == &learned) << 1) | (unsigned(&choice == &steady) << 2));
            if (!branch) continue;
            Tape t = *this;
            t.bills += p.cost.predictions;
            t.quotes += p.quotes;
            t.steps += p.cost.simulated;
            execute(g, t.w, choice.order);
            const auto& plan = choice.replies;
            const auto receipt = plan.law();
            const auto change = t.changing.issue(id, receipt);
            const auto stationary = t.fixed.issue(id, receipt);
            check(bool(change) == changing.supported() && bool(stationary) == fixed.supported(), "timing");
            const auto reply = t.rival.act(g, view(g, t.w));
            const int other = 1-chooser;
            const auto old = t.w.market.firms[other];
            execute(g, t.w, reply);
            const auto& now = t.w.market.firms[other];
            // Only these public increments enter feedback, including
            // on the last day when all remaining trips have settled.
            const int seen = plan.signal({now.paid-old.paid, now.sent-old.sent});
            const bool informative = plan.bill[0] != plan.bill[1];
            if (informative) t.rival.observe(seen);
            if (rival.profile < 4) check(seen < 2, "response mismatch");
            using StatusCode = math::switching::Receipt;
            double lc = -1, ls = -1;
            if (change && stationary) {
                const auto expected = seen == 2 ? StatusCode::unsupported : StatusCode::applied;
                check(t.changing.receive(id, seen) == expected && t.fixed.receive(id, seen) == expected,
                      "inconsistent support");
                if (seen < 2) {
                    lc = -change->at(seen);
                    ls = -stationary->at(seen);
                    if (!informative) check(std::abs(lc)+std::abs(ls) < 1e-11, "censoring");
                }
            }
            record("R", index, rival.profile, branch, id, encode(choice.order), encode(reply), int(informative),
                   seen, lc, ls, now.paid-old.paid, now.sent-old.sent);
            if (t.w.market.finished()) {
                auto f = t.w.market.firms[chooser];
                record("Z", index, rival.profile, branch, chooser, f.profit(), now.profit(), f.served, now.served,
                       f.late, now.late, f.beaten, now.beaten, f.paid, now.paid, t.steps, t.bills, t.quotes,
                       t.rival.moves, t.rival.quotes);
            } else t.run(g, branch);
        }
    }
};
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc != 2 && argc != 3) return 2;
    std::cout << std::setprecision(15);
    const auto maps = dispatch::read_networks(argv[1]);
    int n = 0;
    auto run = [&](dispatch::Key s) {
        const auto& g = maps.at((s >> 17) % maps.size());
        int first = int(s & 1);
        for (int mode = 0; mode < 5; ++mode) {
            dispatch::Tape t{dispatch::start(g, s, first), dispatch::Filter({0, .25, 1}), dispatch::Filter({0, 0, 0}),
                             {mode, {dispatch::math::mix64(s ^ 0xe53123aa465f871dULL)}}, first, n};
            t.run(g, 7u);
        }
        ++n;
    };
    if (argc == 3 && std::string_view(argv[2]) == "--keys") {
        dispatch::Key s;
        while (std::cin >> s) run(s);
        if (!std::cin.eof() || !n) return 2;
    } else {
        if (argc != 2) return 2;
        for (unsigned i = 0; i < 8; ++i) run(17175u + i * 18797u);
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
