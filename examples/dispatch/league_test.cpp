// Fresh legal matches of frozen profiles. Each episode starts from the
// authoritative rules, with an immutable observer and separate generators.
#include "comparison_test.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <set>
#include <string_view>

namespace dispatch {
namespace {
using comparison::check;
constexpr int profiles = 4;
constexpr int challenges = 8;
constexpr std::array<std::string_view, profiles+challenges> archive{
    "25,14,9,65,0,1", "25,14,9,65,1,1", "0,19,6,44,1,1", "0,9,3,84,1,1",
    "0,0,0,100,1,1", "80,40,20,0,1,1", "71,37,2,90,1,1", "26,2,6,81,1,1",
    "61,12,10,4,1,1", "30,15,11,48,1,1", "11,27,18,53,1,1", "44,26,15,29,1,1"};

template<class... T>
void record(const char* type, T... fields) {
    std::cout << type;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}

struct Meter {
    int decisions{}, nodes{}, maximum{}, learned{}, quotes{}, entries{}, contested{}, coverage{};
    int min_cash = initial_cash;
    void use(const Decision& d) {
        ++decisions;
        nodes += d.cost.simulated;
        maximum = std::max(maximum, d.cost.simulated);
        learned += d.cost.predictions;
        coverage += int(d.candidates.size());
    }
};

void play(const Network& g, int map, Key seed, int episode, int group, int candidate, int rival,
          bool inspect) {
    const int first = int(seed & 1);
    auto w = start(g, seed, first);
    const auto original = fingerprint(g, w);
    const auto current = parse_profile(archive.at(candidate));
    const auto other = parse_profile(archive.at(rival));
    record("S", episode, group, map, candidate, rival, first, original);
    std::array<Meter, 2> ledger{};
    std::set<std::pair<int, int>> pending;
    for (int t = 0; t < 2*days; ++t) {
        const auto v = view(g, w);
        const int side = v.market.actor();
        const auto p = (0 == side ? current : other);
        auto& meter = ledger[side];
        check(v.market.turn == t && consistent(g, v), "observation");
        const auto d = decide(g, v, p);
        reconcile(d);
        check(d.nodes_evaluated <= limit && d.side == side && d.observation == v.key &&
              d.cost.simulated == d.nodes_evaluated && (p.trained || d.cost.predictions == 0), "cost");
        meter.use(d);
        const auto m = d.order().loads;
        const auto invoice = quote(g, v.market, m);
        ++meter.quotes;
        check(invoice.status == Status::accepted && invoice.cost == d.winner().bill, "quote");
        const auto& firm = v.market.firms[side];
        meter.min_cash = std::min(meter.min_cash, firm.cash-invoice.cost);
        if (inspect)
            record("D", episode, t, side, v.key, encode(m), d.nodes_evaluated, d.candidates.size(),
                   firm.cash, invoice.cost, invoice.count, d.cost.predictions, d.cost.preparations, d.cost.reuses);
        for (int k = 0; k < fleet; ++k) if (m[k] >= 0) {
            const auto j = v.market.jobs.at(m[k] % batch);
            const auto& vans = v.market.firms[1-side].vans;
            const bool busy = std::ranges::any_of(vans, [&](const Van& van) {
                return van.busy() && van.job.id == m[k];
            });
            check(m[k] == j.id && pending.emplace(side, j.id).second, "duplicate commitment");
            ++meter.entries;
            meter.contested += busy;
            if (!inspect) continue;
            // Price both predictions on exactly this observed departure.
            // This extra offline work cannot change d or feed the policy.
            const auto x = inputs(g, v, k, j);
            const auto fitted = estimate(x, true), fixed = estimate(x, false);
            check(fitted.learned && !fixed.learned && x[0] >= 0 && x[0] <= 3, "predictor support");
            record("P", episode, side, t, j.id, k, busy, x[0], x[1], x[2], x[3], x[4], x[5],
                   fitted.on_time, fitted.delay, fitted.delay_sd, fitted.probability_sd, fixed.on_time, fixed.delay,
                   invoice.bills[k], j.fare, j.due);
        }
        std::vector<Receipt> receipts;
        check(submit(g, w, d.order(), &receipts) == Status::accepted && audit(w.market).empty(), "submission");
        for (const auto& r : receipts) {
            const auto& job = r.trip.job;
            const int day = r.trip.arrival;
            check(pending.erase({r.side, job.id}) == 1 && r.day == day &&
                  settlement(day, job.due, r.trip.first) == r.result, "lost receipt");
            if (inspect)
                record("R", episode, r.side, t, job.id, r.van, r.trip.start, day, r.trip.first,
                       int(r.result), r.trip.bill, r.result == Outcome::delivered ? job.fare : 0);
        }
    }
    check(w.market.finished() && pending.empty(), "unsettled market");
    for (int seat : {0, 1}) {
        const auto& f = w.market.firms[seat];
        const auto& m = ledger[seat];
        check(m.decisions == days && m.entries == f.sent && f.sent == f.served + f.late + f.beaten &&
              m.min_cash >= 0 && f.cash == initial_cash+(days-1)*refill+f.profit(), "final ledger");
        record("E", episode, seat, f.profit(), f.revenue, f.paid, f.sent, f.served, f.late, f.beaten,
               f.cash, m.min_cash, m.contested, m.decisions, m.nodes, m.maximum, m.learned, m.quotes, m.coverage);
    }
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    using namespace dispatch;
    if (argc < 2) return 2;
    std::cout << std::setprecision(17);
    const auto maps = read_networks(argv[1]);
    record("H", model_sha256, relay_fit::training_sha256, limit, profiles, challenges);
    for (int i = 0; i < int(archive.size()); ++i) record("A", i, archive[i]);
    const bool local = argc == 2;
    const bool dev = !local && std::string_view(argv[2]) == "--select";
    if (!local && !dev && std::string_view(argv[2]) != "--held") return 2;
    std::set<int> rivals;
    if (local) rivals = {0, 1, 4};
    else if (dev && argc == 3) for (int j = profiles; j < int(archive.size()); ++j) rivals.insert(j);
    else if (!dev && argc > 3) {
        for (int i = 0; i < profiles; ++i) rivals.insert(i);
        for (int i = 3; i < argc; ++i) {
            const int j = std::stoi(argv[i]);
            check(j >= profiles && j < int(archive.size()), "invalid challenge");
            rivals.insert(j);
        }
    } else return 2;
    int episode = 0, group = 0;
    std::set<Key> used;
    const auto run = [&](Key key) {
        check(used.insert(key).second, "duplicate initial state");
        const int k = int((key >> 17) % maps.size());
        std::set<std::pair<int, int>> pairs;
        for (int j : rivals) for (int i = 0; i < profiles; ++i) {
            pairs.emplace(i, j);
            pairs.emplace(j, i);
        }
        for (auto [left, right] : pairs)
            play(maps.at(k), k, key, ++episode, group, left, right, !dev);
        ++group;
    };
    if (local) for (Key key : {671830u, 919187u, 734089u}) run(key);
    else {
        Key key;
        while (std::cin >> key) run(key);
        if (!std::cin.eof() || !group) return 2;
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
