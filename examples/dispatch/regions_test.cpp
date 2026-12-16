// Two independent public-region bids compete in the same 96-transition
// market. The retail planner still requests only one regional offer.
#include "comparison_test.hpp"
#include "forward.hpp"

#include <chrono>
#include <iostream>
#include <set>
#include <string_view>

namespace dispatch {
namespace {
using comparison::check;

struct Report {
    int shifts{}, eligible{}, trees{}, ordinary{}, missing{}, gained{}, screens{}, restored{}, displaced{};
    std::array<int, 2> accepted{}, paid{}, extra{}, predictions{};
    std::array<long long, 2> nanos{};
    std::array<int, 2> fewer{}, more{}, failed{};
    comparison::Effects effects;
};

// Each region can submit one distinct valid bid from the visible catalog.
// None is assured admission. Do not displace any existing ordinary offer.
void bid(const Catalog& book, Decision& d) {
    std::set<Manifest> prior;
    for (const auto& o : d.candidates) prior.insert(o.loads);
    for (int region = 0; region < 2; ++region) {
        std::optional<Offer> choice;
        for (int van = 0; van < fleet; ++van) {
            for (const auto& lane : book.lanes[van]) {
                if (!lane.admissible || lane.region != region) continue;
                auto loads = idle;
                loads[van] = lane.id;
                if (prior.contains(loads)) continue;
                auto offer = proposal(book, loads, true);
                if (!offer.feasible) continue;
                if (!choice || offer.forecast > choice->forecast) choice = offer;
            }
        }
        if (choice) {
            prior.insert(choice->loads);
            d.candidates.push_back(*choice);
            ++d.cost.group_offers;
        }
    }
}

Decision inspect(const Network& g, const View& v, const Policy& p, int arm) {
    Decision d;
    d.observation = v.key;
    d.turn = v.market.turn;
    d.side = v.market.actor();
    forward::Model model{g, v, p, d.cost, {}};
    const auto& cat = model.prepare(v);
    d.candidates = generate(cat, d.cost);
    bid(cat, d);
    if (d.cost.group_offers != 2) return d;
    search::Limits cfg{limit, replies, ordinary_width, 0, 25, 0, false, true, false, false};
    search::schedule_portfolio(cfg, d.candidates, [&](std::size_t, const Offer& o) {
        if (!model.legal(o)) return search::Role::excluded;
        return o.extra ? search::Role::optional : search::Role::ordinary;
    });
    if (arm == 0) {
        // Historical behaviour after a second optional entry. Same allocator.
        cfg.probe_index = -1;
        cfg.further_probes.clear();
    }
    search::run(model, cfg, d.candidates.size(), d);
    reconcile(d);
    if (arm == 1 && !cfg.staged) {
        int step = 0, ordinary = 0;
        for (const auto& t : d.trials) if (t.phase == search::Phase::tree) {
            const bool extra = d.candidates.at(t.candidate).extra;
            check(t.draw == (extra ? step : ordinary++), "draw drift");
            ++step;
        }
    }
    return d;
}

void paired(const Network& g, Key key, Report& r) {
    Policy p;
    p.extra = false;
    auto w = start(g, key, int(key & 1));
    while (!w.market.finished()) {
        ++r.shifts;
        const auto v = view(g, w);
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();
        const Decision active = inspect(g, v, p, 1);
        if (active.cost.group_offers != 2) {
            w = comparison::apply(g, w, decide(g, v, p));
            continue;
        }
        ++r.eligible;
        const auto next = Clock::now();
        const Decision old = inspect(g, v, p, 0);
        const auto done = Clock::now();
        r.nanos[0] += std::chrono::duration_cast<std::chrono::nanoseconds>(done - next).count();
        r.nanos[1] += std::chrono::duration_cast<std::chrono::nanoseconds>(next - started).count();
        const bool tree = active.adjudication_mode == "ismcts_ucb";
        r.trees += tree;
        r.fewer[tree] += active.adjudication_panel_draws < old.adjudication_panel_draws;
        r.more[tree] += active.adjudication_panel_draws > old.adjudication_panel_draws;
        check(active.adjudication_mode == old.adjudication_mode && active.candidates.size() == old.candidates.size(),
              "pool or route mismatch");
        for (std::size_t i = 0; i < old.candidates.size(); ++i) {
            const auto& a = old.candidates[i];
            const auto& b = active.candidates[i];
            check(a.loads == b.loads && a.feasible == b.feasible && a.extra == b.extra &&
                  a.forecast == b.forecast && a.bill == b.bill, "changed offer");
            if (a.extra || !a.feasible) continue;
            ++r.ordinary;
            r.missing += std::max(0, a.effective_visits - b.effective_visits);
            r.gained += std::max(0, b.effective_visits - a.effective_visits);
            r.screens += a.allocator_stage_reached == 1;
            r.restored += a.allocator_stage_reached == 1 && b.allocator_stage_reached > 1;
            r.displaced += b.allocator_stage_reached == 1 && a.allocator_stage_reached > 1;
        }
        for (int side : {0, 1}) {
            const auto& d = side ? active : old;
            r.paid[side] += d.nodes_evaluated;
            for (const auto& t : d.trials) r.failed[side] += !t.complete;
            r.predictions[side] += d.cost.predictions;
            for (const auto& o : d.candidates)
                if (o.extra) r.extra[side] += o.nodes_evaluated;
                else r.accepted[side] += o.effective_visits;
        }
        if (active.order() != old.order())
            r.effects.add(comparison::finish(g, w, old, p), comparison::finish(g, w, active, p));
        w = comparison::apply(g, w, active);
    }
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc != 2 && argc != 3) return 2;
    const auto networks = dispatch::read_networks(argv[1]);
    dispatch::Report r;
    if (argc == 3 && std::string_view(argv[2]) == "--keys") {
        dispatch::Key key{};
        while (std::cin >> key) for (const auto& g : networks) dispatch::paired(g, key, r);
        if (!std::cin.eof() || !r.shifts) return 2;
    } else {
        if (argc != 2) return 2;
        for (int seed = 0; seed < 8; ++seed)
            for (const auto& g : networks) dispatch::paired(g, 83040 + seed, r);
        if (r.eligible <= r.trees || r.trees == 0) return 3;
    }
    std::cout << "shifts " << r.shifts << " paired " << r.eligible << " trees " << r.trees
              << " ordinary " << r.ordinary << " shortfall " << r.missing << " gain " << r.gained
              << " screened " << r.screens << " restored " << r.restored << " displaced " << r.displaced << '\n';
    for (int i : {0, 1})
        std::cout << i << " paid " << r.paid[i] << " optional " << r.extra[i] << " votes " << r.accepted[i]
                  << " predictions " << r.predictions[i] << '\n';
    std::cout << "panel draws fewer " << r.fewer[0] << " more " << r.more[0]
              << " failed " << r.failed[0] << ' ' << r.failed[1]
              << " us " << r.nanos[0] / 1000 << ' ' << r.nanos[1] / 1000 << '\n';
    r.effects.print("replaced");
    return r.accepted[0] + r.gained == r.accepted[1] + r.missing ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
