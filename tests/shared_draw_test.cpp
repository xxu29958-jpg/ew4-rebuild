// Independent consumer of the common-panel scheduler and ordered arithmetic.
// Delays in a single depot can be reused. Rebalancing spends a joint reserve.
#include "adversary.hpp"
#include "ordered_terms.hpp"
#include "panel_search.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace ew4;
using namespace search;
using Terms = algorithms::OrderedTerms;

void check(bool ok) {
    if (!ok) throw std::logic_error("depot comparison failed");
}

struct Contract : Assessment {
    int id;
    explicit Contract(int i) : id(i) {}
};
struct Log : SearchRecord<Contract> {
    std::vector<Trial> trials;
    std::vector<Panel> panels;
    void record(Trial t) { trials.push_back(t); }
    void record(Panel p) { panels.push_back(p); }
};

struct Fleet {
    std::uint32_t seed;
    bool share;
    int readings = 0;
    bool early = false;
    bool quote = false;
    using Key = int;
    using Signature = int;
    using Notes = int;
    using Binding = int;
    struct Depot {
        int stock, orders, loss, fine;
        bool closed, insured;
        bool operator==(const Depot&) const = default;
    };
    struct State {
        int draw = 0, contract = -1, credits = 0;
        std::array<Depot, 4> depot{};
    };
    struct Response {
        State state;
        int value, index;
    };
    using Counter = Response;
    struct Change {
        Depot from, to;
        int draw;
    };
    using Transfers = algorithms::LocalTransitions<Change>;

    int key(const Contract& c) const { return c.id; }
    int key(const Response& r) const { return r.index; }
    int signature(const Contract& c) const { return c.id; }
    int value(const Response& r) const { return r.value; }
    int close_slot(const std::vector<Contract>&, const std::vector<int>& pool,
                   const std::vector<int>&, std::size_t n) const { return pool.at(n); }
    void begin(Contract&) const {}
    void screened(Contract&) const {}
    void uncontested(Contract&) const {}
    void bind(Contract&, int, const Response&, const Counter&, int, Binding&) const {}
    void finish(Contract&, Notes, Binding, bool) const {}
    RiskScore score(const Contract&, std::vector<int> data) const {
        return summarize_risk(std::move(data), {.25, 0, 0, 0});
    }
    State observed() const { return {}; }
    State draw(State s, int d) const {
        s.draw = d;
        for (int i = 0; i < 4; ++i) {
            std::uint32_t x = seed + 0x9e3779b9u * d + 0x85ebca6bu * i;
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            s.depot[i] = {2 + int(x % 9), 3 + int((x >> 4) % 7), 1 + int((x >> 9) % 5),
                          3 + int((x >> 13) % 7), i != 0 && ((x >> 18) % 11 == 0), (x >> 24) % 5 == 0};
        }
        return s;
    }
    int minimum_panel_cost(const State& s, int count) const {
        if (!quote || count < 1 || count > 3) return 0;
        // Each contract pays for dispatch, a recovery decision and all
        // open depots in the final pass. The initial pass pays at least
        // once for each open depot and separately for every insured one.
        int open = 0, insured = 0;
        for (const auto& depot : s.depot) if (!depot.closed) {
            ++open;
            insured += depot.insured;
        }
        if (!open) return 0;
        // The three distinct contracts deposit at different depots.
        // A changed uninsured open depot has two distinct initial states
        // whenever there is also another contract in the panel.
        const int exempt = int(s.depot.size()) - open + insured;
        const int changed = count > 1 ? std::max(0, count - exempt) : 0;
        return count * (open + 2) + open + (count - 1) * insured + changed;
    }
    static int evaluate(const State& s, Terms* tape = nullptr) {
        Terms::Sum sum(s.credits * 3, tape, 4);
        for (int i = 0; i < 4; ++i) {
            const auto& x = s.depot[i];
            sum.begin(i);
            sum.add_product(9., std::min(x.stock, x.orders));
            if (x.stock < x.orders) sum.add_product(-x.fine, x.orders - x.stock);
            else if (x.stock > x.orders) sum -= (x.stock - x.orders) * 2;
        }
        return static_cast<int>(sum.finish());
    }
    auto play(State s, const Contract& c, Notes&, Terms* tape = nullptr) const {
        s.contract = c.id;
        s.credits = 2 - c.id;
        s.depot[(seed + c.id) % 4].stock += 1 + c.id;
        return std::pair{s, evaluate(s, tape)};
    }

    std::vector<Response> responses(const State& s, int, int cap, int& cursor, bool* cut,
                                    Transfers* shared = nullptr, ReuseCost* reservation = nullptr) {
        std::vector<Response> out;
        for (int i = 0; i < 4; ++i) {
            if (s.depot[i].closed) continue;
            State next = s;
            Terms tape;
            auto* local = s.depot[i].insured ? nullptr : shared;
            if (local) {
                auto same = [&](const Change& a) { return a.draw == s.draw && a.from == s.depot[i]; };
                if (auto r = local->recover(i, same, tape); r &&
                    (!reservation || reservation->reuse(cursor, cap))) {
                    next.depot[i] = r->effect.to;
                    ++readings;
                    out.push_back({next, static_cast<int>(r->value), i});
                    continue;
                }
            }
            if (!charge_node(cursor, cap, cut)) break;
            auto& x = next.depot[i];
            x.stock = std::max(0, x.stock - x.loss);
            // An automatic insurance claim spends shared funds. This
            // transition is never a donor, even with the same depot.
            if (x.insured && x.stock < x.orders && next.credits) {
                ++x.stock;
                --next.credits;
            }
            const int points = evaluate(next, local ? &tape : nullptr);
            if (local) local->remember(i, tape, [&] { return Change{s.depot[i], x, s.draw}; });
            out.push_back({next, points, i});
        }
        return out;
    }

    // Further play tests ownership, policy-specific funds and reads on
    // other depots. Neither this choice nor its score can be copied.
    Counter best(const Response& r, int cap, int& cursor, bool* cut) const {
        if (!charge_node(cursor, cap, cut)) return r;
        State repair = r.state;
        auto& local = repair.depot[r.index];
        if (repair.credits > 0 && local.stock < local.orders) {
            --repair.credits;
            ++local.stock;
        }
        for (int j = 0; j < 4 && local.stock < local.orders; ++j) {
            auto& donor = repair.depot[j];
            if (!donor.closed && donor.stock > donor.orders) {
                ++local.stock;
                --donor.stock;
                break;
            }
        }
        const int v = evaluate(repair);
        return v > r.value ? Counter{repair, v, r.index} : r;
    }
    auto follow(const Counter& c, int cap, int& cursor, bool* cut) {
        return responses(c.state, c.value, cap, cursor, cut);
    }

    struct ReplyPath : IndependentReplies {
        Terms tape;
        auto project(Fleet& m, State s, const Contract& c, Notes& notes) {
            return m.play(s, c, notes, m.early ? &tape : nullptr);
        }
    };
    struct Round {
        Transfers pool{};
        int left;
        bool enabled;
        ReuseCost* reservation = nullptr;
        int recovered{};
        int recovered_steps() const { return recovered; }
        auto play(Fleet& m, State s, const Contract& c, Notes& notes) {
            return m.play(s, c, notes, enabled ? pool.begin(--left > 0) : nullptr);
        }
        auto responses(ReplyPath& path, Fleet& m, const State& s, int base,
                       int cap, int& cursor, bool* cut) {
            if (enabled && reservation) {
                if (auto* next = pool.begin(--left > 0)) *next = std::move(path.tape);
            }
            const int before = m.readings;
            auto replies = m.responses(s, base, cap, cursor, cut, enabled ? &pool : nullptr, reservation);
            recovered += m.readings - before;
            return replies;
        }
        void finish(bool complete) { pool.finish(complete); }
    };
    Round contender_round(int width, ReuseCost& credits) const { return Round{{}, width, early, &credits}; }
    Round final_round(int width) const { return Round{{}, width, share}; }
};

Log evaluate(std::uint32_t seed, bool share, bool print) {
    Fleet fleet{seed, share};
    Limits limits{96, 4, 2, 0, 25, 0, false, true, true, false};
    Log result;
    result.candidates = {Contract(0), Contract(1)};
    halving(fleet, limits, {0, 1}, result);
    check(result.adjudication_finalists == 2 && result.adjudication_panel_horizon == 4);
    int paid = 0, reads = 0;
    for (const auto& t : result.trials) {
        reads += t.reused_steps;
        if (t.reused_steps) check(share && t.phase == Phase::final_panel && !t.reused_depth);
        check(t.before == paid && paid <= t.after && t.after <= t.limit && t.limit <= 96);
        paid = t.after;
    }
    check(paid == result.nodes_evaluated && reads == fleet.readings);
    const int n = result.adjudication_panel_draws;
    for (const auto& x : result.candidates) check(x.risk_support == n && x.belief_draws == n);
    if (print) {
        std::cout << seed << ' ' << share << ' ' << paid << ' ' << fleet.readings << ' '
                  << n << ' ' << result.chosen_candidate_id;
        for (const auto& c : result.candidates)
            std::cout << ' ' << c.base_score << ' ' << c.expected_belief_score << ' '
                      << c.worst_belief_score << ' ' << c.total_score;
        for (auto& t : result.trials)
            if (t.phase == Phase::final_panel && t.draw < n) std::cout << ' ' << t.value;
        std::cout << '\n';
    }
    return result;
}

bool compare(std::uint32_t seed, bool print) {
    const auto old = evaluate(seed, false, print);
    const auto next = evaluate(seed, true, print);
    const int n = old.adjudication_panel_draws;
    check(next.adjudication_panel_draws >= n);
    for (std::size_t i = 0; i < old.trials.size(); ++i) {
        const auto& a = old.trials[i];
        if (a.phase == Phase::final_panel && a.draw >= n) break;
        const auto& b = next.trials.at(i);
        check(a.candidate == b.candidate && a.draw == b.draw && a.phase == b.phase &&
              a.value == b.value && a.complete == b.complete && b.after <= a.after);
    }
    return n < next.adjudication_panel_draws;
}

// Three contracts, two views of the same budget. Only one may
// assemble paid sub-transitions while comparing all three offers.
Log contracts(std::uint32_t seed, bool early, bool print, bool extend = false, bool quote = false) {
    Fleet fleet{seed, true};
    fleet.early = early;
    fleet.quote = quote;
    Limits limits{96, 4, 3, 0, 25, 0, false, true, true, false};
    limits.extend_final_draws = extend;
    Log log;
    log.candidates = {Contract(0), Contract(1), Contract(2)};
    halving(fleet, limits, {0, 1, 2}, log);
    int actual = 0, returned = 0, late = 0;
    for (const auto& t : log.trials) {
        check(t.before == actual && t.after >= actual && t.after <= t.limit && t.limit <= 96);
        if (t.phase == Phase::final_panel) late += t.reused_steps;
        else {
            check(!t.reused_steps || (early && t.phase == Phase::contender));
            returned += t.reused_steps;
        }
        actual = t.after;
    }
    const int n = log.adjudication_panel_draws;
    check(returned + late == fleet.readings);
    check(log.nodes_evaluated == actual && n >= 2 && log.adjudication_panel_horizon == 4);
    if (print) {
        std::cout << seed << ' ' << early << ' ' << actual << ' ' << returned << ' '
                  << log.contender_nodes_spent << ' ' << log.adjudication_finalists << ' '
                  << n << ' ' << log.chosen_candidate_id;
        for (const auto& c : log.candidates)
            std::cout << ' ' << c.base_score << ' ' << c.expected_belief_score << ' '
                      << c.worst_belief_score << ' ' << c.total_score << ' ' << c.allocator_stage_reached;
        for (const auto& t : log.trials)
            if (t.phase == Phase::final_panel && t.draw < n) std::cout << ' ' << t.value;
        std::cout << '\n';
    }
    return log;
}

bool admission(std::uint32_t seed, bool print) {
    const auto a = contracts(seed, false, print);
    const auto b = contracts(seed, true, print);
    check(a.adjudication_finalists == b.adjudication_finalists);
    check(a.adjudication_panel_draws <= b.adjudication_panel_draws);
    int credit = 0;
    for (std::size_t i = 0; i < a.trials.size(); ++i) {
        const auto& x = a.trials[i];
        if (x.phase == Phase::final_panel && x.draw >= a.adjudication_panel_draws) break;
        const auto& y = b.trials.at(i);
        check(x.phase == y.phase && x.draw == y.draw && x.candidate == y.candidate &&
              x.complete == y.complete && x.value == y.value && x.reused_depth == y.reused_depth);
        credit += y.reused_steps - x.reused_steps;
        check(x.after == y.after + credit);
    }
    for (int i = 0; i < 3; ++i)
        check(a.candidates[i].allocator_stage_reached == b.candidates[i].allocator_stage_reached);
    if (a.adjudication_panel_draws == b.adjudication_panel_draws)
        check(a.chosen_candidate_id == b.chosen_candidate_id);
    return a.adjudication_panel_draws < b.adjudication_panel_draws;
}

// Compare the same fixed admission prefix on fresh scenarios. The previous
// failed attempt, if any, also stays paid and cannot be replayed.
bool residual(std::uint32_t seed, bool print) {
    const auto a = contracts(seed, true, print);
    const auto b = contracts(seed, true, print, true);
    const auto guarded = contracts(seed, true, print, true, true);
    check(b.adjudication_panel_draws == guarded.adjudication_panel_draws &&
          b.chosen_candidate_id == guarded.chosen_candidate_id &&
          b.nodes_evaluated >= guarded.nodes_evaluated);
    for (std::size_t i = 0; i < b.candidates.size(); ++i) {
        const auto& x = b.candidates[i];
        const auto& y = guarded.candidates[i];
        check(x.total_score == y.total_score && x.allocator_stage_reached == y.allocator_stage_reached &&
              x.effective_visits == y.effective_visits && x.risk_support == y.risk_support);
    }
    check(a.adjudication_finalists == b.adjudication_finalists);
    check(a.adjudication_panel_draws <= b.adjudication_panel_draws);
    for (std::size_t i = 0; i < a.trials.size(); ++i) {
        const auto& x = a.trials[i];
        const auto& y = b.trials.at(i);
        check(x.candidate == y.candidate && x.draw == y.draw && x.phase == y.phase &&
              x.before == y.before && x.after == y.after && x.limit == y.limit &&
              x.reused_depth == y.reused_depth && x.complete == y.complete && x.value == y.value &&
              x.shared_from == y.shared_from && x.composed_leaves == y.composed_leaves &&
              x.reused_steps == y.reused_steps);
    }
    if (!a.panels.back().complete) check(a.trials.size() == b.trials.size());
    for (int i = 0; i < 3; ++i) {
        const auto& x = a.candidates[i];
        const auto& y = b.candidates[i];
        check(x.allocator_stage_reached == y.allocator_stage_reached);
        check(x.risk_support <= y.risk_support && x.root_visits <= y.root_visits);
        if (y.allocator_stage_reached == 3) check(y.risk_support == b.adjudication_panel_draws);
    }
    if (a.adjudication_panel_draws == b.adjudication_panel_draws)
        check(a.chosen_candidate_id == b.chosen_candidate_id);
    return a.adjudication_panel_draws < b.adjudication_panel_draws;
}

// Public witnesses. Hold evaluation days out of both searches. A common
// prefix and more completed draws do not order the eventual losses.
int later(std::uint32_t seed, int id) {
    Fleet rule{seed, false};
    Contract plan(id);
    std::vector<int> out;
    auto worst = [](const auto& choices) {
        return *std::min_element(choices.begin(), choices.end(),
                                 [](const auto& a, const auto& b) { return a.value < b.value; });
    };
    for (int day = 64; day < 192; ++day) {
        int used = 0, notes = 0;
        bool cut = false;
        auto [s, base] = rule.play(rule.draw({}, day), plan, notes);
        const auto drop = worst(rule.responses(s, base, 96, used, &cut));
        const auto repair = rule.best(drop, 96, used, &cut);
        const auto last = worst(rule.follow(repair, 96, used, &cut));
        check(!cut);
        out.push_back(followup_score(std::min(base, repair.value), repair.value, last.value));
    }
    return rule.score(plan, std::move(out)).total_score;
}
// The extra decision can win, lose or tie in the next period. These
// witnesses belong to the test corpus only, never to the bidding policy.
void admission_witnesses() {
    auto difference = [](std::uint32_t seed) {
        const auto a = contracts(seed, false, false);
        const auto b = contracts(seed, true, false);
        check(a.chosen_candidate_id != b.chosen_candidate_id);
        check(a.adjudication_panel_draws == 4 && b.adjudication_panel_draws == 5);
        return later(seed, b.chosen_candidate_id) - later(seed, a.chosen_candidate_id);
    };
    check(difference(4030) == 1);
    check(difference(4040) == 0);
    check(difference(4048) == -1);
}

// Independent enumeration of the three depot statuses at four sites,
// all nonempty networks and every set of distinct deposit destinations.
void quoted_starts() {
    Fleet fleet{0, true};
    fleet.quote = true;
    int cases = 0;
    for (int code = 1; code < 81; ++code) {
        Fleet::State s;
        int config = code;
        for (auto& site : s.depot) {
            site.closed = config % 3 == 0;
            site.insured = config % 3 == 2;
            config /= 3;
        }
        for (int k = 1; k <= 3; ++k) {
            int least = 96;
            for (unsigned mask = 1; mask < 16; ++mask) {
                if (std::popcount(mask) != k) continue;
                int fees = 2 * k;
                for (unsigned i = 0; i < 4; ++i) {
                    if (s.depot[i].closed) continue;
                    unsigned charged = 0;
                    for (unsigned j = 0; j < 4; ++j) {
                        if ((mask & (1u << j)) == 0) continue;
                        charged |= 1u << (s.depot[i].insured ? j : unsigned(i == j));
                        ++fees;
                    }
                    fees += std::popcount(charged);
                }
                least = std::min(least, fees);
            }
            check(fleet.minimum_panel_cost(s, k) == least);
            ++cases;
        }
    }
    check(cases == 240);
    check(fleet.minimum_panel_cost({}, 0) == 0 && fleet.minimum_panel_cost({}, 4) == 0);
    fleet.quote = false;
    check(fleet.minimum_panel_cost({}, 2) == 0);
}

void residual_witnesses() {
    auto difference = [](std::uint32_t seed) {
        const auto a = contracts(seed, true, false);
        const auto b = contracts(seed, true, false, true, true);
        check(a.chosen_candidate_id != b.chosen_candidate_id);
        check(a.adjudication_panel_draws == 4 && b.adjudication_panel_draws == 5);
        return later(seed, b.chosen_candidate_id) - later(seed, a.chosen_candidate_id);
    };
    check(difference(60052) == 10);
    check(difference(60072) == -1);
    check(difference(60310) == 0);
    const auto unguarded = contracts(60000, true, false, true);
    const auto guarded = contracts(60000, true, false, true, true);
    check(unguarded.nodes_evaluated == 96 && guarded.nodes_evaluated == 79);
    check(unguarded.adjudication_panel_draws == 4 && guarded.adjudication_panel_draws == 4);
}

void evidence_limits() {
    auto difference = [](std::uint32_t seed) {
        const auto a = evaluate(seed, false, false);
        const auto b = evaluate(seed, true, false);
        check(a.chosen_candidate_id != b.chosen_candidate_id);
        check(b.adjudication_panel_draws == a.adjudication_panel_draws + 1);
        return later(seed, b.chosen_candidate_id) - later(seed, a.chosen_candidate_id);
    };
    check(difference(231223101u) == -4);
    check(difference(1651219335u) == 2);
    check(difference(3655029104u) == 0);
    // A stopped group has a cost, but no fifth observation.
    const auto cut = evaluate(1076056268u, true, false);
    const auto prior = evaluate(1076056268u, false, false);
    check(cut.nodes_evaluated == 96 && !cut.trials.back().complete);
    check(cut.adjudication_panel_draws == 4 && cut.chosen_candidate_id == prior.chosen_candidate_id);
    for (int i = 0; i < 2; ++i) {
        const auto& x = cut.candidates[i];
        const auto& y = prior.candidates[i];
        check(x.expected_belief_score == y.expected_belief_score &&
              x.worst_belief_score == y.worst_belief_score && x.total_score == y.total_score);
    }
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--cases") {
        std::uint32_t seed;
        while (std::cin >> seed) compare(seed, true);
        return std::cin.eof() && std::cout ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--admission") {
        std::uint32_t seed;
        while (std::cin >> seed) admission(seed, true);
        return std::cin.eof() && std::cout ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--residual") {
        std::uint32_t seed;
        while (std::cin >> seed) residual(seed, true);
        return std::cin.eof() && std::cout ? 0 : 1;
    }
    if (argc != 1) return 2;
    evidence_limits();
    admission_witnesses();
    residual_witnesses();
    quoted_starts();
    int longer = 0;
    for (std::uint32_t seed = 0; seed < 256; ++seed) longer += compare(seed, false);
    check(longer > 0 && longer < 256);
    int additional = 0;
    for (std::uint32_t seed = 0; seed < 256; ++seed) additional += admission(seed, false);
    check(additional > 0 && additional < 256);
    int extended = 0;
    for (std::uint32_t seed = 0; seed < 256; ++seed) extended += residual(seed, false);
    check(extended > 0 && extended < 256);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
