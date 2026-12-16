// Independent adapter check on historical observations. This executable is
// excluded from Relay's strategy identity and is never linked into either game.
#include "adversary.hpp"
#include "catalog.hpp"
#include "comparison_test.hpp"
#include "deferred_reviews.hpp"
#include "evolution.hpp"
#include "journal.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace dispatch {
void scenarios(std::ostream&, const Network&, const View&, const Manifest&, bool);
namespace {
void require(bool ok) {
    if (!ok) throw std::logic_error("priority audit failed");
}

struct State {
    World w;
    bool operator==(const State& other) const {
        const auto& b = other.w;
        return w.market == b.market && w.beliefs == b.beliefs && w.jam == b.jam &&
               w.traffic.state == b.traffic.state && w.demand.state == b.demand.state;
    }
};
struct Frame {
    State end;
    Manifest jobs;
    int value;
    std::vector<Receipt> receipts;
    bool operator==(const Frame&) const = default;
};
struct Tail {
    std::optional<Frame> response, followup;
};
struct Trace {
    Manifest jobs, sequence;
    Invoice invoice;
    std::vector<Frame> frames;
    bool saved_first{}, saved_tail{};
    int paid{};
    int rank() const { return frames.back().value; }
};

// No Match, true jam, real traffic stream, other firm's policy or later
// orders enter a review. Each side responds to its own simulated observation.
struct Review {
    const Network& g;
    const View& v;
    Policy policy;
    State root;
    int ceiling;
    int reference{}, paid{};
    Cost cost{};
    std::map<Manifest, Frame> firsts;
    search::LastContinuation<State, Tail> memory;
    std::vector<Trace> rows;

    Review(const Network& map, const View& observed, Policy p)
        : g(map), v(observed), policy(p), root{sample(g, v, 0, true)},
          ceiling(6 * std::min(3, 2 * days - v.market.turn)) {
        require(consistent(g, v) && !v.market.finished() && valid(policy));
    }
    Manifest react(const State& state) {
        return Catalog(g, view(g, state.w), policy, cost).reactions().at(0);
    }
    Frame advance(const State& from, Manifest jobs, int& used, int cap) {
        require(search::charge_node(used, cap));
        const auto seen = view(g, from.w);
        Frame step{from, jobs, 0, {}};
        Command command{seen.key, seen.market.turn, seen.market.actor(), jobs};
        require(submit(g, step.end.w, command, &step.receipts) == Status::accepted);
        require(audit(step.end.w.market).empty());
        step.value = balance(g, step.end.w, v.market.actor(), policy, cost, nullptr);
        return step;
    }

    // Plain loop without caching or horizon helpers. Compare all intermediate
    // commands, receipts, beliefs, resources, prices and both random streams.
    void compare(const Trace& row, bool original) {
        int check = 0;
        auto from = root;
        for (std::size_t i = 0; i < row.frames.size(); ++i) {
            const auto step = advance(from, i ? react(from) : row.jobs, check, 3);
            require(row.frames[i] == step);
            from = step.end;
        }
        require(check == ceiling / 6);
        if (original) reference += check;
    }

    std::optional<int> rate(Manifest jobs, Manifest order, bool original) {
        const int before = paid;
        auto& row = rows.emplace_back(Trace{jobs, order, quote(g, v.market, jobs), {}});
        if (row.invoice.status != Status::accepted) {
            require(!original);
            return {};
        }
        auto it = firsts.find(jobs);
        row.saved_first = it != firsts.end();
        if (!row.saved_first) it = firsts.emplace(jobs, advance(root, jobs, paid, ceiling)).first;
        const auto& first = it->second;
        Tail tail;
        const auto result = memory.evaluate(first.end, tail, first.value, [&](int zero) {
            // Unit coefficients telescope to the unmodified final balance.
            return search::extend_horizon(zero, first.end, true, 1.0, 1.0,
                [&](const State& start, State& next) -> std::optional<int> {
                    if (start.w.market.finished()) return {};
                    tail.response = advance(start, react(start), paid, ceiling);
                    next = tail.response->end;
                    return tail.response->value - first.value;
                },
                [&](const State& next) -> std::optional<int> {
                    if (next.w.market.finished()) return {};
                    tail.followup = advance(next, react(next), paid, ceiling);
                    return tail.followup->value - tail.response.value().value;
                },
                [&](const State& end, int depth) {
                    require(depth == (tail.response ? 2 : 1));
                    require(end == (tail.response ? tail.response->end : first.end));
                });
        });
        require(result.has_response == tail.response.has_value() && result.has_followup == tail.followup.has_value());
        row.saved_tail = memory.reused();
        row.paid = paid - before;
        row.frames.push_back(first);
        if (tail.response) row.frames.push_back(*tail.response);
        if (tail.followup) row.frames.push_back(*tail.followup);
        require(result.score == row.rank());
        compare(row, original);
        return row.rank();
    }

    int run() {
        Catalog menu(g, v, policy, cost);
        Manifest order{0, 1, 2}, primary{}, fallback{};
        for (int k : order) {
            const int last = static_cast<int>(menu.options[k].size()) - 1;
            primary[k] = std::min(1, last);
            fallback[k] = std::min(2, last);
        }
        int incumbent = 0;
        std::set<Manifest> seen;
        do {
            const auto m = menu.assemble(order, primary, fallback);
            seen.insert(m);
            const auto value = rate(m, order, true).value();
            if (value > rows.at(incumbent).rank()) incumbent = static_cast<int>(rows.size()) - 1;
        } while (std::next_permutation(order.begin(), order.end()));
        require(reference == ceiling && rows.size() == 6);
        const auto seed = rows.at(incumbent).jobs;
        const auto saved = 6u - static_cast<unsigned>(firsts.size());
        const auto complete = memory.complete_reuses();
        const int baseline = paid;
        int k = 0;
        std::size_t j = 0;
        // Scan one-van substitutions of the original winner in catalogue
        // order. An invalid combined order spends one slot. Never recycle
        // new hits, shortened endpoints or unspent work in another review.
        const auto best = search::review_spares<Manifest>(saved, complete, rows.at(incumbent).rank(),
            [&]() -> std::optional<Manifest> {
                for (; k < fleet; ++k, j = 0) {
                    while (j < menu.options[k].size()) {
                        auto m = seed;
                        m[k] = menu.options[k][j++];
                        if (seen.insert(m).second) return m;
                    }
                }
                return {};
            },
            [&](Manifest m) { return rate(m, idle, false); });
        require(rows.size() - 6 <= std::min(saved, complete) && paid <= reference);
        require(paid - baseline <= 3 * static_cast<int>(rows.size() - 6));
        if (best) {
            for (int i = 6; i < static_cast<int>(rows.size()); ++i)
                if (rows[i].jobs == *best) return i;
            throw std::logic_error("unbound spare");
        }
        return incumbent;
    }
};

std::string triple(Manifest m) {
    return std::to_string(m[0]) + "," + std::to_string(m[1]) + "," + std::to_string(m[2]);
}

void print(std::ostream& out, const Network& g, const View& v, const Policy& p, const Command& history) {
    Review check(g, v, p);
    const int winner = check.run();
    const auto old = quote(g, v.market, history.loads);
    require(old.status == Status::accepted);
    int i = 0;
    for (const auto& row : check.rows) {
        out << v.market.turn << '\t' << v.market.actor() << '\t' << v.key << '\t' << triple(history.loads)
            << '\t' << old.cost << '\t' << i << '\t' << (i < 6 ? triple(row.sequence) : "-")
            << '\t' << (i == winner) << '\t' << triple(row.jobs) << '\t' << describe(row.invoice.status)
            << '\t' << (row.frames.empty() ? -1 : row.invoice.cost)
            << '\t' << row.saved_first << '\t' << row.saved_tail << '\t' << row.paid;
        for (std::size_t t = 0; t < 3; ++t) {
            if (t >= row.frames.size()) out << "\t-\t-\t-\t-\t-";
            else {
                const auto& frame = row.frames[t];
                const auto& w = frame.end.w;
                out << '\t' << (t ? triple(frame.jobs) : std::to_string(frame.receipts.size()))
                    << '\t' << frame.value << '\t' << fingerprint(g, w)
                    << '\t' << w.traffic.state << '\t' << w.demand.state;
            }
        }
        out << '\n';
        ++i;
    }
}

// Stress just the two predeclared orders. Each has one first dispatch,
// up to two reactions and up to two replies per reaction. No credit moves
// between arms. The adapter chooses the smaller manifest on equal replies.
struct Pair {
    int turn{};
    std::array<Manifest, 2> choices{};
};
std::vector<Pair> read_pairs() {
    std::string line;
    int n{};
    require(bool(std::getline(std::cin, line)) && bool(std::istringstream(line) >> n));
    require(line == std::to_string(n) && n > 0 && n <= 2 * days - 2);
    std::vector<Pair> list;
    for (int i = 0; i < n; ++i) {
        Pair p;
        require(bool(std::getline(std::cin, line)) && line.size() < 100);
        std::istringstream input(line);
        require(bool(input >> p.turn) && p.turn >= 0 && p.turn + 2 < days * 2);
        require(list.empty() || p.turn > list.back().turn);
        for (auto& m : p.choices)
            for (auto& id : m) require(bool(input >> id) && id >= -1 && id < days * batch);
        require(p.choices[0] != p.choices[1] && !(input >> line));
        list.push_back(p);
    }
    return list;
}

void challenge(std::ostream& out, const Network& g, const View& v, Policy p, Manifest m, int arm) {
    constexpr int cap = 7;
    Review check(g, v, p);
    int used = 0;
    const auto first = check.advance(check.root, m, used, cap);
    auto branches = [&](const State& from, int budget, int& cursor) {
        Catalog menu(g, view(g, from.w), p, check.cost);
        std::vector<Frame> options;
        for (auto jobs : menu.reactions()) options.push_back(check.advance(from, jobs, cursor, budget));
        require(!options.empty() && options.size() <= 2);
        return options;
    };
    Frame chosen{};
    std::vector<std::vector<Frame>> leaves;
    std::vector<std::pair<Frame, Frame>> grid;
    auto binding = search::minimax_reply(cap, used, chosen,
        [&](int budget, int& cursor) { return branches(first.end, budget, cursor); },
        [&](const Frame& response, int budget, int& cursor) {
            const auto& answers = leaves.emplace_back(branches(response.end, budget, cursor));
            return *std::max_element(answers.begin(), answers.end(), [](const auto& a, const auto& b) {
                return a.value == b.value ? a.jobs > b.jobs : a.value < b.value;
            });
        },
        [](const Frame& step) { return step.value; },
        [&](const Frame& r, const Frame& c) { grid.emplace_back(r, c); });
    require(binding && grid.size() == leaves.size() && used <= cap);
    for (std::size_t i = 0; i < grid.size(); ++i) {
        const auto& [reaction, best] = grid[i];
        const bool worst = *binding == reaction;
        require(!worst || best == chosen);
        for (const auto& reply : leaves[i]) {
            const auto result = search::counter_value(first.value, reaction.value, reply.value, true);
            out << v.market.turn << '\t' << v.key << '\t' << arm << '\t' << used << '\t'
                << triple(m) << '\t' << first.value << '\t' << fingerprint(g, first.end.w) << '\t'
                << triple(reaction.jobs) << '\t' << reaction.value << '\t' << fingerprint(g, reaction.end.w)
                << '\t' << triple(reply.jobs) << '\t' << reply.value << '\t' << fingerprint(g, reply.end.w)
                << '\t' << result.pressure << '\t' << result.recovery << '\t' << (best == reply)
                << '\t' << worst << '\n';
        }
    }
}

// Recover views from the configuration-checked journal. The solver
// gets one view, never the recorded winner, the peer's information or a suffix.
void competition(std::ostream& out, const Network& g, const std::vector<View>& views,
                 const std::array<Policy, 2>& policies, unsigned turns, bool paths) {
    out << RELAY_AUDITOR_SHA256 << '\n';
    for (const auto& v : views) {
        if (!(turns & (1u << v.market.turn))) continue;
        auto p = policies.at(v.market.actor());
        require(p.extra);
        for (int arm : {0, 1}) {
            p.extra = arm != 0;
            const auto d = inspect_decision(g, v, p);
            require(d.observation == v.key && d.turn == v.market.turn && d.side == v.market.actor());
            out << "D\t" << d.turn << '\t' << d.side << '\t' << d.observation << '\t' << arm
                << '\t' << d.screen_nodes_spent << '\t' << d.contender_nodes_spent << '\t' << d.final_nodes_spent
                << '\t' << d.adjudication_finalists << '\t' << d.adjudication_panel_draws
                << '\t' << d.adjudication_mode << '\t' << d.nodes_evaluated << '\t' << d.candidates.size() << '\n';
            for (const auto& c : d.candidates) {
                require(c.feasible && quote(g, v.market, c.loads).status == Status::accepted);
                out << "C\t" << triple(c.loads) << '\t' << c.allocator_stage_reached
                    << '\t' << c.root_visits << '\t' << c.nodes_evaluated
                    << '\t' << (c.id == d.chosen_candidate_id) << '\t' << c.extra << '\n';
            }
            if (!paths) continue;
            out << "V\t" << d.paths.size() << '\n';
            for (const auto& visit : d.paths) {
                const auto& a = visit.attempt;
                out << "T\t" << triple(d.candidates.at(a.candidate).loads) << '\t' << a.draw
                    << '\t' << a.before << '\t' << a.limit << '\t' << a.after << '\t' << a.value
                    << '\t' << a.complete << '\t' << visit.depth << '\t' << visit.reply_cut;
                for (int x : visit.spent) out << '\t' << x;
                for (int x : visit.choices) out << '\t' << x;
                for (int x : visit.keys) out << '\t' << x;
                out << '\n';
            }
        }
    }
}

// Hold all six priority orders and every previously reviewed substitution
// fixed. Only the additional reviews may draw from the normal offer stream.
// No access to the realized market until both review winners are frozen.
struct DeferredFacts {
    int shifts{}, shortened{}, offered{}, requests{}, verified{}, refills{}, refused{};
    int budget{}, before{}, shared{}, after{}, active{}, additional{};
    int reused_tails{}, different_receipts{};
    bool detail{};
    comparison::Effects effects;
};

std::array<Manifest, 2> compare_reviews(const Network& g, const View& v, Policy p, DeferredFacts& facts) {
    Cost cost{};
    const Catalog menu(g, v, p, cost);
    const auto offers = generate(menu, cost);
    require(!offers.empty());
    const auto better = [](const Offer& x, const Offer& y) { return x.forecast > y.forecast; };
    search::DeferredReviews<Manifest, Offer, 6> window;
    std::vector<Offer> ranked;
    for (const auto& item : offers) {
        require(item.feasible && quote(g, v.market, item.loads).status == Status::accepted);
        ranked.push_back(item);
        window.consider(item.loads, item, better);
    }
    facts.offered += static_cast<int>(ranked.size());
    Review old(g, v, p), next(g, v, p);
    const int chosen = old.run();
    const auto& first = old.rows;
    const int depth = old.ceiling / 6;
    ++facts.shifts;
    facts.shortened += depth < 3;
    facts.requests += static_cast<int>(first.size());
    facts.refills += static_cast<int>(first.size()) - 6;
    facts.budget += old.ceiling;
    facts.before += old.paid;
    std::set<Manifest> identities;
    std::map<Manifest, std::size_t> paid;
    int winner = 0;
    for (int i = 0; i < static_cast<int>(first.size()); ++i) {
        const auto& r = first[i];
        if (i < 6) {
            require(identities.insert(r.sequence).second);
            window.request(r.sequence, r.jobs, true);
        } else {
            window.refill(r.jobs);
        }
        const auto [it, fresh] = paid.emplace(r.jobs, next.rows.size());
        if (fresh) next.rate(r.jobs, r.sequence, false);
        const auto& z = next.rows.at(it->second);
        require(z.frames == r.frames && z.jobs == r.jobs && z.invoice.status == r.invoice.status &&
                z.invoice.cost == r.invoice.cost && z.invoice.count == r.invoice.count &&
                z.invoice.bills == r.invoice.bills);
        if (z.frames.empty()) {
            require(i >= 6 && fresh && z.invoice.status != Status::accepted);
            ++facts.refused;
        } else {
            facts.verified += static_cast<int>(z.frames.size());
            if (z.rank() > first[winner].rank()) winner = i;
        }
    }
    require(winner == chosen && next.paid <= old.paid && paid.size() <= 6);
    facts.shared += next.paid;
    for (const auto& [key, pos] : paid) window.paid(key, next.rows.at(pos).frames.size() == 3);
    // Independent full-history sort, one slot per unseen order. In this
    // model every accepted order has the same remaining horizon.
    std::stable_sort(ranked.begin(), ranked.end(), better);
    std::vector<Manifest> expected, actual;
    if (depth == 3) {
        for (const auto& item : ranked) {
            if (expected.size() + paid.size() == 6) break;
            if (!paid.contains(item.loads) &&
                std::find(expected.begin(), expected.end(), item.loads) == expected.end())
                expected.push_back(item.loads);
        }
    }
    const auto& prior = first[winner];
    int best = prior.rank();
    auto pick = prior.jobs;
    const auto result = window.finish(best, [&](const Offer& offer) {
        actual.push_back(offer.loads);
        const auto value = next.rate(offer.loads, idle, false);
        const auto& row = next.rows.back();
        require(value && row.frames.size() == 3 && !row.saved_first);
        if (row.saved_tail) {
            auto prior_row = std::next(next.rows.rbegin());
            while (prior_row != next.rows.rend() && prior_row->frames.empty()) ++prior_row;
            require(prior_row != next.rows.rend() && row.jobs != prior_row->jobs && row.paid == 1);
            require(row.frames[0].end == prior_row->frames[0].end &&
                    row.frames[1] == prior_row->frames[1] && row.frames[2] == prior_row->frames[2]);
            ++facts.reused_tails;
            facts.different_receipts += row.frames[0].receipts != prior_row->frames[0].receipts;
            if (facts.detail) std::cout << "shared " << v.market.turn << ' ' << triple(prior_row->jobs)
                                        << ' ' << triple(row.jobs) << '\n';
        } else {
            require(row.paid == 3);
        }
        if (*value > best) {
            best = *value;
            pick = offer.loads;
        }
        return value;
    });
    require(actual == expected && next.paid <= old.ceiling && old.paid <= old.ceiling);
    require((result ? result->loads : prior.jobs) == pick && bool(result) == (best > prior.rank()));
    facts.after += next.paid;
    facts.active += !actual.empty();
    facts.additional += static_cast<int>(actual.size());
    return {prior.jobs, pick};
}

comparison::Result continue_dispatch(const Network& g, World w, Manifest jobs, Policy p) {
    const auto v = view(g, w);
    const int who = v.market.actor();
    const int paid = v.market.firms[who].paid;
    const auto bill = quote(g, v.market, jobs);
    require(bill.status == Status::accepted);
    require(submit(g, w, {v.key, v.market.turn, who, jobs}) == Status::accepted &&
            w.market.firms[who].paid == paid + bill.cost && audit(w.market).empty());
    while (!w.market.finished()) {
        const auto d = decide(g, view(g, w), p);
        require(d.nodes_evaluated <= limit);
        w = comparison::apply(g, w, d);
    }
    return {w.market.firms[who], w.market.firms[1 - who]};
}

// Two vans can exchange a job, settle with different receipts and
// nevertheless give exactly the same information to the next decision.
void test_distinct_orders(const Network& g) {
    const auto w = start(g, 27026, 0);
    const auto first = decide(g, view(g, w), Policy{});
    const auto next = comparison::apply(g, w, first);
    const auto v = view(g, next);
    Review probe(g, v, Policy{});
    require(probe.rate({1, -1, 0}, idle, false).has_value());
    require(probe.rate({1, 0, -1}, idle, false).has_value());
    require(probe.rate(idle, idle, false).has_value());
    const auto& a = probe.rows[0];
    const auto& b = probe.rows[1];
    const auto& c = probe.rows[2];
    require(a.jobs != b.jobs && a.frames[0].receipts != b.frames[0].receipts &&
            a.frames[0].end == b.frames[0].end && a.frames[1] == b.frames[1] && a.frames[2] == b.frames[2]);
    require(!b.saved_first && b.saved_tail && b.paid == 1);
    require(!(c.frames[0].end == b.frames[0].end) && !c.saved_tail && c.paid == 3);
}

void deferred_check(const char* networks, bool from_input, bool detail) {
    const auto maps = read_networks(networks);
    const Policy policy;
    DeferredFacts facts;
    facts.detail = detail;
    std::set<Key> keys;
    if (from_input) {
        Key k;
        while (std::cin >> k) require(keys.insert(k).second);
        require(std::cin.eof() && !keys.empty());
    } else {
        const auto fixture = std::find_if(maps.begin(), maps.end(), [](const Network& g) { return g.name == "ridge"; });
        require(fixture != maps.end());
        test_distinct_orders(*fixture);
        for (int i = 0; i < 8; ++i) keys.insert(27001 + i);
    }
    for (auto key : keys) for (const auto& g : maps) {
        if (detail) std::cout << "case " << g.name << ' ' << key << '\n';
        auto w = start(g, key, int(key & 1));
        while (!w.market.finished()) {
            const auto seen = view(g, w);
            const auto pair = compare_reviews(g, seen, policy, facts);
            if (pair[0] != pair[1]) {
                const auto a = continue_dispatch(g, w, pair[0], policy);
                const auto b = continue_dispatch(g, w, pair[1], policy);
                facts.effects.add(a, b);
                if (detail) {
                    std::cout << "change " << seen.market.turn << ' ' << seen.market.actor()
                              << ' ' << triple(pair[0]) << ' ' << triple(pair[1]);
                    for (const auto& end : {a, b}) for (const auto& firm : end)
                        std::cout << ' ' << firm.profit() << ' ' << firm.served << ' ' << firm.late << ' ' << firm.beaten;
                    std::cout << '\n';
                }
            }
            const auto d = decide(g, seen, policy);
            require(d.nodes_evaluated <= limit);
            w = comparison::apply(g, w, d);
        }
    }
    const auto& t = facts;
    require(t.after - t.shared == 3 * t.additional - 2 * t.reused_tails);
    std::cout << "shifts " << t.shifts << " short " << t.shortened << " offers " << t.offered
              << " requests " << t.requests << " frames " << t.verified << " refills " << t.refills
              << " refused " << t.refused << " budget " << t.budget << " before " << t.before
              << " shared " << t.shared << " after " << t.after << " active " << t.active
              << " additional " << t.additional << " reused_tails " << t.reused_tails
              << " different_receipts " << t.different_receipts << '\n';
    t.effects.print("deferred");
    if (!from_input) require(t.active && t.shortened && t.refills && t.before > t.shared);
}

void run(const char* networks, bool compare, bool tickets, unsigned turns, bool paths) {
    const auto maps = read_networks(networks);
    std::string name, source, left, right, header;
    require(bool(std::getline(std::cin, header)) && header.size() < 256);
    std::istringstream args(header);
    require(bool(args >> name >> source >> left >> right) && header == name + " " + source + " " + left + " " + right);
    require(source.size() == 64 && source.find_first_not_of("0123456789abcdef") == std::string::npos);
    const std::array policy{parse_profile(left), parse_profile(right)};
    const Key config = checksum(std::string(rules_id) + "/" + source + "/" + std::string(model_sha256)
                                 + "/" + left + "/" + right + "/" + std::to_string(limit));
    const auto found = std::find_if(maps.begin(), maps.end(), [&](const Network& g) { return g.name == name; });
    require(found != maps.end());
    const auto& g = *found;
    const auto pairs = compare ? read_pairs() : std::vector<Pair>{};
    std::string data(8192, '\0');
    std::cin.read(data.data(), static_cast<std::streamsize>(data.size()));
    require(std::cin.eof());
    data.resize(static_cast<std::size_t>(std::cin.gcount()));
    std::vector<View> observations;
    const auto game = restore(g, data, config, &observations);
    require(game.world.market.finished() && observations.size() == 2 * days);
    std::ostringstream out;
    out << name << ' ' << g.identity << ' ' << source << ' ' << model_sha256 << ' ' << config
        << ' ' << game.seed << ' ' << game.first << ' ' << fingerprint(g, game.world) << '\n';
    if (turns) {
        competition(out, g, observations, policy, turns, paths);
        std::cout << out.str();
        return;
    }
    if (tickets) {
        // Finish the entire forecast before exposing any outcome to the reader.
        for (const auto& v : observations)
            scenarios(out, g, v, game.log.at(v.market.turn).command.loads, policy.at(v.market.actor()).trained);
        for (const auto& e : game.delivered) {
            const auto& t = e.trip;
            out << "R\t" << e.side << '\t' << e.van << '\t' << e.day << '\t' << t.at << '\t' << t.job.to
                << '\t' << t.job.id << '\t' << t.start << '\t' << t.job.due << '\t' << t.job.fare
                << '\t' << t.bill << '\t' << int(e.result) << '\n';
        }
        std::cout << out.str();
        return;
    }
    if (compare) {
        out << "turn\tview\tarm\tnodes\tjobs\tvalue1\tstate1\treaction\tvalue2\tstate2\treply\tvalue3\tstate3"
               "\tpressure\trecovery\tbest\tworst\n";
        for (const auto& pair : pairs) {
            const auto& v = observations.at(pair.turn);
            for (int arm : {0, 1}) challenge(out, g, v, policy.at(v.market.actor()), pair.choices[arm], arm);
        }
        std::cout << out.str();
        return;
    }
    out << "turn\tside\tview\thistory\thistory_bill\tslot\tsequence\twon\tjobs\tstatus\tbill"
           "\tfirst_hit\ttail_hit\tpaid\tarrivals\tvalue1\tstate1\ttraffic1\tdemand1"
           "\treaction\tvalue2\tstate2\ttraffic2\tdemand2\treply\tvalue3\tstate3\ttraffic3\tdemand3\n";
    for (const auto& v : observations)
        print(out, g, v, policy.at(v.market.actor()), game.log.at(v.market.turn).command);
    std::cout << out.str();
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) {
    try {
        const bool detail = argc == 3 && std::string_view(argv[2]) == "--deferred-detail";
        if (detail || (argc == 3 && (std::string_view(argv[2]) == "--deferred" ||
                                     std::string_view(argv[2]) == "--deferred-keys"))) {
            dispatch::deferred_check(argv[1], std::string_view(argv[2]) != "--deferred", detail);
            return 0;
        }
        const bool compare = argc == 3 && std::string_view(argv[2]) == "--responses";
        const bool tickets = argc == 3 && std::string_view(argv[2]) == "--scenarios";
        unsigned turns = 0;
        const bool paths = argc == 4 && std::string_view(argv[2]) == "--visits";
        if (paths || (argc == 4 && std::string_view(argv[2]) == "--competition")) {
            const auto value = std::stoul(argv[3]);
            if (!value || value >= (1ul << (2 * dispatch::days)) || std::to_string(value) != argv[3])
                throw std::invalid_argument("invalid observation mask");
            turns = static_cast<unsigned>(value);
        }
        if (argc != 2 && !compare && !tickets && !turns)
            throw std::invalid_argument("usage: relay_priority networks.txt [--responses|--scenarios|--competition mask|--visits mask|--deferred|--deferred-keys|--deferred-detail]");
        dispatch::run(argv[1], compare, tickets, turns, paths);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
