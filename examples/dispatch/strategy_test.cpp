#include "journal.hpp"
#include "planner.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>

namespace dispatch {
namespace {
void check(bool ok, const char* reason) {
    if (!ok) throw std::logic_error(reason);
}
template<class E, class F>
void reject(F test) {
    try { test(); }
    catch (const E&) { return; }
    throw std::runtime_error("expected rejection");
}
bool same(const Decision& a, const Decision& b) {
    using Base = search::SearchRecord<Offer>;
    return static_cast<const Base&>(a) == static_cast<const Base&>(b) &&
           a.screen_path == b.screen_path && a.order() == b.order() && a.cost == b.cost && a.trials.size() == b.trials.size();
}

struct Counts {
    int actions{}, nodes{}, committed{}, trained{}, changes{}, change_same_set{}, held{};
    int prepared{}, reused{}, predictions{}, evolved{}, filled{}, regional{}, selected{}, replies_seen{};
    int single{}, tree{}, staged{}, broad{}, changed_when_disturbed{};
    int late{}, beaten{}, delivered{}, partial{}, complete{}, refused{};
    int high{};
};

void verify(const Network& g, Key seed, Counts& c) {
    auto match = begin(g, seed, int(seed & 1));
    while (!match.world.market.finished()) {
        auto& s = match.world;
        const auto before = fingerprint(g, s);
        const auto v = view(g, s);
        Policy p;
        auto d = decide(g, v, p);
        if (d.adjudication_mode.starts_with("staged_")) {
            check(d.screen_path.reference >= 0 && d.adjudicated.basis == search::Comparison::shared,
                  "missing screening reference");
            const auto asked = d.conditioned(d.screen_path.reference);
            check(asked.levels[0].witness == d.chosen_candidate_id &&
                  asked.levels[0].value == d.winner().total_score, "inconsistent decision");
            for (std::size_t k = 0; k < asked.levels.size(); ++k) {
                const auto& a = asked.levels[k];
                const auto& b = d.screen_path.levels[k];
                check(a.value == b.value && a.support == b.support && a.ties == b.ties,
                      "conditional projection changed");
            }
            for (int slot : d.adjudicated.slots) {
                const auto path = d.conditioned(slot);
                check(path.levels.back().value == d.candidates.at(slot).total_score, "wrong offer");
                check(*path.cost(1) + *path.cost(2) + *path.cost(3) ==
                      std::int64_t{d.winner().total_score} - d.candidates.at(slot).total_score,
                      "repeated loss");
            }
        } else {
            check(d.screen_path.reference == -1 && !d.conditioned(d.chosen_candidate_id).levels[0].value,
                  "unsupported projection");
        }
        check(fingerprint(g, s) == before, "planning consumed live state");
        auto counterfactual = s;
        counterfactual.demand.next();
        counterfactual.traffic.next();
        counterfactual.beliefs[1 - d.side] = {};
        counterfactual.jam = (s.jam + 1) % stops;
        auto replay = inspect_decision(g, view(g, counterfactual), p);
        std::size_t index = 0;
        for (const auto& t : d.trials) {
            if (t.phase != search::Phase::tree) continue;
            const auto& path = replay.paths.at(index++);
            const auto& a = path.attempt;
            check(a.phase == t.phase && a.candidate == t.candidate && a.draw == t.draw &&
                  a.before == t.before && a.after == t.after && a.limit == t.limit &&
                  a.complete == t.complete && a.value == t.value, "observer changed an attempt");
            check(1 + path.spent[0] + path.spent[1] + path.spent[2] == t.after - t.before, "unpaid path");
            check(path.spent == path.choices, "dispatch charges one transition per option");
        }
        check(index == replay.paths.size(), "unexpected visits");
        check(same(d, replay), "hidden variation changed the dispatch");
        ++c.held;
        p.trained = false;
        auto prior = decide(g, v, p);
        check(prior.cost.predictions == 0, "fixed estimator called the learned head");
        c.changes += d.order() != prior.order();
        c.trained += d.cost.predictions > 0;

        p.trained = true;
        p.extra = false;
        std::vector<Manifest> ordinary;
        for (auto& o : d.candidates) if (!o.extra) ordinary.push_back(o.loads);
        auto standard = decide(g, v, p);
        check(ordinary.size() == standard.candidates.size(), "optional changed ordinary count");
        for (std::size_t i = 0; i < ordinary.size(); ++i)
            check(ordinary[i] == standard.candidates[i].loads, "ordinary displacement");
        auto fixed = compare(g, v, p, ordinary);
        check(fixed.order() == standard.order() && fixed.candidates == standard.candidates &&
              fixed.nodes_evaluated == standard.nodes_evaluated, "external offer drift");
        p.trained = false;
        auto fixed_prior = compare(g, v, p, ordinary);
        c.change_same_set += fixed.order() != fixed_prior.order();
        if (d.cost.group_offers) {
            ++c.regional;
            c.selected += d.winner().extra;
            c.changed_when_disturbed += standard.order() != d.order() && !d.winner().extra;
        }
        c.prepared += d.cost.preparations;
        c.reused += d.cost.reuses;
        c.predictions += d.cost.predictions;
        c.evolved += d.cost.genomes;
        c.filled += d.cost.refills;
        c.replies_seen += d.winner().reply >= 0;
        c.nodes += d.nodes_evaluated;
        c.high = std::max(c.high, d.nodes_evaluated);
        if (d.adjudication_mode.starts_with("staged_")) ++c.staged;
        else if (d.adjudication_mode == "single_or_non_ismcts") ++c.single;
        else if (d.adjudication_mode == "ismcts_ucb") ++c.tree;
        c.broad += d.max_search_depth >= 4;
        for (auto& panel : d.panels) {
            c.partial += !panel.complete;
            c.complete += panel.complete;
        }
        ++c.actions;
        if (!v.market.turn) {
            auto stale = v;
            ++stale.market.firms[0].cash;
            reject<std::invalid_argument>([&] { decide(g, stale, p); });
            auto swapped = v;
            swapped.belief.weight[0] ^= 1;
            reject<std::invalid_argument>([&] { decide(g, swapped, p); });
            const Manifest invalid{5000, -1, -1};
            auto extra = compare(g, v, p, {invalid, idle, invalid, idle});
            check(extra.cost.rejections == 2 && extra.candidates.size() == 2 && extra.winner().loads == idle &&
                  extra.candidates.front().nodes_evaluated == 0, "invalid admission");
            reject<std::invalid_argument>([&] { compare(g, v, p, {invalid}); });
            reject<std::invalid_argument>([&] { compare(g, v, p, std::vector<Manifest>(100, idle)); });
            auto over = d;
            ++over.trials.back().after;
            reject<std::logic_error>([&] { reconcile(over); });
            auto wrong = d.order();
            wrong.side ^= 1;
            check(apply(g, match, wrong) == Status::authority, "wrong side accepted");
            wrong = d.order();
            wrong.view ^= 1;
            check(apply(g, match, wrong) == Status::stale && before == fingerprint(g, s), "stale decision");
            ++c.refused;
        }
        const auto old_paid = s.market.firms[d.side].paid;
        auto result = apply(g, match, d.order());
        check(result == Status::accepted && s.market.firms[d.side].paid == old_paid + d.winner().bill,
              "selection changed after planning");
        ++c.committed;
        if (s.market.turn == 5 || s.market.turn == 12) {
            auto resumed = restore(g, save(g, match, 16), 16);
            check(same(decide(g, view(g, resumed.world), {}), decide(g, view(g, s), {})), "resume decision drift");
        }
    }
    for (auto& f : match.world.market.firms) {
        c.delivered += f.served;
        c.late += f.late;
        c.beaten += f.beaten;
    }
    reject<std::invalid_argument>([&] { decide(g, view(g, match.world), {}); });
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    using namespace dispatch;
    if (argc != 2) return 2;
    auto all = read_networks(argv[1]);
    for (const char* profile : {"-1,2,3,60,1,1", "81,20,3,65,0,1", "0 0 0 0 0 0", "1,1,1,1,1,2"})
        reject<std::invalid_argument>([&] { parse_profile(profile); });
    Inputs bad{};
    bad[0] = std::numeric_limits<float>::quiet_NaN();
    check(!estimate(bad, true).learned, "fallback");
    Counts c{};
    for (auto& g : all) for (Key seed = 3700; seed < 3706; ++seed) verify(g, seed, c);
    std::cout << "decisions " << c.actions << " submitted " << c.committed << " hidden " << c.held
              << " nodes " << c.nodes << " max " << c.high << " prepare " << c.prepared << " reuse " << c.reused
              << " model " << c.trained << " predictions " << c.predictions << " changed " << c.changes
              << " fixed-menu " << c.change_same_set << '\n'
              << "genomes " << c.evolved << " refill " << c.filled << " regional " << c.regional
              << " selected " << c.selected << " other_change " << c.changed_when_disturbed
              << " reply " << c.replies_seen << " single " << c.single << " tree " << c.tree
              << " staged " << c.staged << " depth4 " << c.broad << " panels " << c.complete
              << " partial " << c.partial << " negatives " << c.refused << '\n'
              << "served " << c.delivered << " late " << c.late << " beaten " << c.beaten << '\n';
    check(c.actions == c.committed && c.held == c.actions && c.changes && c.change_same_set && c.broad &&
          c.staged && c.tree && c.single && c.regional && c.reused && c.predictions && c.replies_seen &&
          c.evolved && c.filled && c.delivered && c.late && c.beaten, "missing transfer path");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
