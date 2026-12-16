// Independent costs on two sampling streams. A service response may use
// the same rate on another route, while the whole contract stays distinct.
#include "adversary.hpp"
#include "bounded_search.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace {
using namespace ew4::search;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Offer : Assessment {
    int id, accepted = 0, witness = -1;
    explicit Offer(int code) : id(code) {}
};

struct Audit : SearchRecord<Offer> {
    std::vector<TreeVisit> path;
    void record(const TreeVisit& v) { path.push_back(v); }
};

struct Rates {
    using Key = int;
    using Signature = int;
    struct Notes {};
    using Binding = int;
    using Screen = int;
    struct State { int scenario, route; };
    struct Step { State s; int k, price; };
    using Response = Step;
    using Counter = Step;

    std::uint64_t seed;
    bool certified;
    bool fixed_width;
    int paid = 0;
    // Where a request is served matters to the physical ledger only.
    std::vector<std::array<int, 4>> opening_and_requests{};
    int at(int scenario, int route, int field) const {
        auto x = seed + (scenario * 711ULL + route * 29ULL + field) * 0x9e3779b97f4a7c15ULL;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        return int((x ^ (x >> 31)) % 1009);
    }
    bool legal(const Offer&) const { return true; }
    int key(const Offer& o) const { return o.id; }
    int key(Step s) const { return s.k; }
    int signature(const Offer& o) const { return key(o); }
    int value(Step s) const { return s.price; }
    int close_slot(const std::vector<Offer>&, const std::vector<int>& pool, const std::vector<int>&,
                   std::size_t k) const { return pool.at(k); }
    State observed() const { return {-1, -1}; }
    State draw(State, int i) const { return {i, -1}; }
    Screen screen(Offer& o) {
        ++paid;
        return o.total_score = o.base_score = at(1, o.id, 0) % 53;
    }
    void deepen(int, int&, Screen&, Offer&) const { throw std::logic_error("unexpected stage"); }
    auto checkpoint(Offer& o) {
        return [&o, old = o.accepted] { o.accepted = old; };
    }
    std::pair<State, int> play(State s, Offer& o, Notes&) {
        ++paid;
        ++o.accepted;
        s.route = o.id;
        opening_and_requests.push_back({s.scenario, s.route, 1, 0});
        return {s, at(s.scenario, o.id, 1) % 203 - 101};
    }
    bool resolves_at_limit() const { return certified; }
    bool tree_payments_only() const { return fixed_width; }

    // Local price is independent of the receiving route. A previous
    // response at the same draw can be used only on a matching tariff.
    using Table = std::array<int, 6>;
    static constexpr int missing = -1;
    struct Store {
        Table rate, tariff;
        int scenario = -1;
        Store() { rate.fill(missing); tariff.fill(missing); }
    };
    int tariff(State s, int j) const {
        return at(s.scenario, s.route, j + 8) % 3 == 0 ? s.route : 0;
    }
    int price(State s, int j) const {
        return at(s.scenario, tariff(s, j), j + 16) % 124;
    }
    bool request(State s, int phase, int j, int limit, int& cursor, bool* cut, ReuseCost* credit) {
        if (!credit || !credit->reuse(cursor, limit)) {
            if (!charge_node(cursor, limit, cut)) return false;
            ++paid;
        }
        opening_and_requests.push_back({s.scenario, s.route, phase, j});
        return true;
    }
    struct ReplyPath : IndependentReplies {
        Store local;
        auto responses(Rates& m, State s, int base, int cap, int& cursor, bool* cut,
                       Store* other = nullptr, ReuseCost* cost = nullptr) {
            std::vector<Step> out;
            local.scenario = s.scenario;
            if (other) check(other->scenario == s.scenario, "wrong scenario");
            const int n = m.at(s.scenario, s.route, 2) % 7;
            for (int j = 0; j < n; ++j) {
                const int key = m.tariff(s, j);
                const bool ready = other && other->tariff[j] == key;
                if (!m.request(s, 2, j, cap, cursor, cut, ready ? cost : nullptr)) break;
                local.tariff[j] = key;
                local.rate[j] = ready ? other->rate[j] : m.price(s, j);
                out.push_back({s, j + 1, base - local.rate[j]});
            }
            return out;
        }
        auto leaves(Rates& m, State s, Step, Step counter, int cap, int& cursor, bool* cut, TerminalCost& c) {
            std::vector<Step> out;
            check(s.scenario == local.scenario, "lost local evidence");
            const int n = m.at(s.scenario, s.route, 3) % 7;
            for (int j = 0; j < n; ++j) {
                const bool hit = local.rate[j] != missing && m.at(s.scenario, s.route, j + 22) % 3 != 0;
                if (!m.request(s, 4, j, cap, cursor, cut, hit ? &c : nullptr)) break;
                out.push_back({s, j + 1, counter.price - (hit ? local.rate[j] : m.price(s, j))});
            }
            return out;
        }
    };
    struct Round {
        ReuseCost& cost;
        int index = 0;
        Store previous;
        // The first response must continue to live even as other roots run.
        const State* source = nullptr;
        auto responses(ReplyPath& path, Rates& m, const State& s, int base, int cap, int& cursor, bool* cut) {
            if (index++ == 0) {
                source = &s;
                auto rows = path.responses(m, s, base, cap, cursor, cut);
                previous = path.local;
                return rows;
            }
            check(index == 2 && source && source->scenario == s.scenario && source->route != s.route, "bad source");
            return path.responses(m, s, base, cap, cursor, cut, &previous, &cost);
        }
        void finish(bool ok) { if (!ok) source = nullptr; }
    };
    Round tree_round(ReuseCost& cost) { return {cost, 0, {}, nullptr}; }
    auto counters(Step r, int cap, int& cursor, bool* cut = nullptr) {
        std::vector<Step> out;
        if (at(r.s.scenario, r.s.route, 4) % 2) out.push_back({r.s, 0, r.price});
        int n = at(r.s.scenario, r.s.route, 5) % 5;
        if (!fixed_width) n = std::min(n, cap - cursor);
        for (int j = 0; j < n; ++j) {
            if (!request(r.s, 3, j, cap, cursor, cut, nullptr)) break;
            out.push_back({r.s, j + 1, r.price + j * 9});
        }
        return out;
    }
    Step best(Step, int, int&, bool*) const { throw std::logic_error("unexpected panel"); }
    std::vector<Step> follow(Step, int, int&, bool*) const { throw std::logic_error("unexpected panel"); }
    static constexpr RiskAdjustment risk{.25, 0, 0, 0};
    RiskScore score(const Offer&, std::vector<int> x) const { return summarize_risk(std::move(x), risk); }
    void rank(Offer& o) const { o.total_score = risk(o.expected_belief_score, o.worst_belief_score); }
    void begin(Offer&) {}
    void screened(Offer&) {}
    void bind(Offer&, int, Step, Step c, int draw, Binding& b) { b = draw * 8 + c.k; }
    void note_reply(Offer&, Step, Step) {}
    void uncontested(Offer&) {}
    Notes notes(Screen) { return {}; }
    void finish(Offer& o, Notes, Binding b, bool) { o.witness = b; }
    void finish_screen(Offer&, Screen) {}
};

// Compare ordered requests, including the old unpaid boundary, instead
// of checking only a final choice or total count.
struct Summary {
    int cases{}, prior{}, recovered{}, coexisting{}, reopened{}, new_visits{}, accepted{}, truncated{},
        changed{}, switched_first{}, held{}, counter{}, follow{}, at_limit{}, one{}, attempted{}, extra_paid{}, prior_failed{};
};

struct Result {
    Audit log;
    int width;
    std::vector<std::array<int, 4>> queries;
};

Result execute(std::uint64_t seed, int cap, bool enable, bool exact, bool last, bool fixed = true,
               int minimum = 0, bool multiple = false) {
    Audit log;
    Rates model{seed, exact, fixed};
    const int count = 2 + model.at(0, 3, 5) % 6;
    const int prefix = 2 + model.at(0, 4, 5) % (count - 1);
    const int index = model.at(0, 5, 5) % prefix;
    for (int i = 0; i < count; ++i) log.candidates.emplace_back(i);
    Limits cfg{cap, 6, count, minimum, 25, 0, false, true, false, false};
    cfg.stable_roots = true;
    cfg.probe_index = index;
    if (multiple) {
        cfg.probe_index = std::min(index, (index + 1) % prefix);
        cfg.further_probes = {std::max(index, (index + 1) % prefix)};
    }
    cfg.share_tree_steps = enable;
    cfg.last_tree_opening = last;
    run(model, cfg, prefix, log);
    check(model.paid == log.nodes_evaluated && model.paid <= cap, "unbalanced payment");
    int position = count;
    std::array<int, 7> uses{}, costs{};
    bool stopped = false;
    for (const auto& v : log.path) {
        const auto& e = v.attempt;
        check(!stopped && e.before == position && e.before < e.after && e.after <= e.limit && e.limit <= cap,
              "tree invoice");
        check(e.after - e.before == 1 + v.spent[0] + v.spent[1] + v.spent[2] &&
              *std::min_element(v.spent.begin(), v.spent.end()) >= 0, "stage invoice");
        if (v.extension) check(e.complete == !v.pending_layer, "partial extension");
        stopped = v.pending_layer != 0;
        uses[e.candidate] += e.complete;
        costs[e.candidate] += e.after - e.before;
        position = e.after;
    }
    check(position == log.nodes_evaluated, "missing charge");
    for (const auto& o : log.candidates)
        check(o.accepted == uses[o.id] && o.root_visits == uses[o.id] && o.nodes_evaluated == 1 + costs[o.id],
              "incorrect support or unrestored note");
    return {std::move(log), prefix, std::move(model.opening_and_requests)};
}

int prefix(const Result& x, const Result& y) {
    const auto& a = x.log;
    const auto& b = y.log;
    check(a.path.size() <= b.path.size() && a.candidates.size() == b.candidates.size(), "lost attempt");
    check(x.queries.size() <= y.queries.size() &&
          std::equal(x.queries.begin(), x.queries.end(), y.queries.begin()), "old request changed");
    int new_votes = 0;
    for (std::size_t j = 0; j < b.path.size(); ++j) {
        const auto& w = b.path[j];
        if (j >= a.path.size()) {
            check(w.extension, "unmarked new visit");
            new_votes += w.attempt.complete;
            continue;
        }
        const auto& v = a.path[j];
        check(v.attempt.candidate == w.attempt.candidate && v.attempt.draw == w.attempt.draw &&
              v.extension == w.extension, "route displaced");
        if (!v.pending_layer) {
            check(v.attempt.complete == w.attempt.complete && v.attempt.value == w.attempt.value &&
                  v.depth == w.depth && v.reply_cut == w.reply_cut && v.choices == w.choices && v.keys == w.keys &&
                  v.attempt.composed_leaves == w.attempt.composed_leaves && !w.pending_layer, "prior vote changed");
        } else {
            check(!w.pending_layer || w.pending_layer >= v.pending_layer, "lost layer");
            for (int i = 0; i < v.pending_layer - 2; ++i)
                check(v.keys[i] == w.keys[i] && v.choices[i] == w.choices[i], "completed level changed");
            new_votes += w.attempt.complete;
        }
    }
    if (!new_votes) {
        check(a.chosen_candidate_id == b.chosen_candidate_id, "switch without evidence");
        for (std::size_t i = 0; i < b.candidates.size(); ++i) {
            auto left = a.candidates[i];
            const auto& right = b.candidates[i];
            left.nodes_evaluated = right.nodes_evaluated;
            check(left.witness == right.witness && static_cast<const Assessment&>(left) == right, "stale binding");
        }
    }
    return new_votes;
}

void experiment(std::uint64_t seed, int cap, Summary& counts) {
    auto control = execute(seed, cap, false, true, false);
    auto shared = execute(seed, cap, true, true, false);
    const auto& a = control.log;
    const auto& b = shared.log;
    const int votes = prefix(control, shared);
    ++counts.cases;
    counts.prior += static_cast<int>(a.path.size());
    counts.new_visits += static_cast<int>(b.path.size() - a.path.size());
    counts.accepted += votes;
    counts.changed += a.chosen_candidate_id != b.chosen_candidate_id;
    counts.prior_failed += !!a.path.back().pending_layer;
    counts.reopened += a.path.back().pending_layer && b.path[a.path.size() - 1].attempt.complete;
    counts.truncated += !!b.path.back().pending_layer;
    counts.extra_paid += b.nodes_evaluated - a.nodes_evaluated;
    int reads = 0;
    for (const auto& v : b.path) {
        const auto& e = v.attempt;
        reads += e.reused_steps;
        counts.coexisting += e.reused_steps && e.composed_leaves;
        counts.held += e.reused_steps && e.limit < cap;
        counts.at_limit += e.reused_steps && e.after == cap;
        counts.counter += v.pending_layer == 3;
        counts.follow += v.pending_layer == 4;
    }
    counts.recovered += reads;
    if (!reads)
        check(!votes && a.path.size() == b.path.size() && a.nodes_evaluated == b.nodes_evaluated,
              "no-hit intervention");
    if (b.nodes_evaluated == cap - 1 && !b.path.back().pending_layer) {
        auto extra = execute(seed, cap, true, true, true);
        const int extra_votes = prefix(shared, extra);
        check(extra.log.nodes_evaluated == cap && extra.log.path.size() == b.path.size() + 1,
              "single credit miscount");
        ++counts.attempted;
        counts.one += extra_votes;
        counts.switched_first += b.chosen_candidate_id != extra.log.chosen_candidate_id;
    }
    if (seed % 127 == 0) {
        auto regular = execute(seed, cap, false, true, false, false);
        auto limited = execute(seed, cap, true, true, false, false);
        check(!prefix(regular, limited) && regular.log.nodes_evaluated == limited.log.nodes_evaluated &&
              std::none_of(limited.log.path.begin(), limited.log.path.end(),
                           [](const TreeVisit& v) { return v.attempt.reused_steps != 0; }), "exposed quota");
        auto fallback = execute(seed, cap, true, false, true);
        check(!prefix(control, fallback) && fallback.log.nodes_evaluated == a.nodes_evaluated,
              "uncertified adapter changed");
    }
}

// Marking a second prefix entry must not create a third sample stream.
// With no ordinary entry in the prefix we revert to the real clock.
void multiple_proposals() {
    int reads = 0, pairs = 0, additional = 0, votes = 0;
    for (std::uint64_t seed = 95100; seed < 96124; ++seed) {
        const auto control = execute(seed, 96, false, true, false, true, 0, true);
        const auto active = execute(seed, 96, true, true, false, true, 0, true);
        votes += prefix(control, active);
        std::array<int, 512> counts{};
        for (const auto& v : active.log.path) {
            check(++counts.at(v.attempt.draw) <= (active.width == 2 ? 1 : 2), "third vote in paired draw");
            reads += v.attempt.reused_steps;
            pairs += counts.at(v.attempt.draw) == 2;
        }
        additional += static_cast<int>(active.log.path.size() - control.log.path.size());
    }
    check(pairs && reads && votes, "missing paired evidence");
    std::cout << "joint 1024 pairs " << pairs << " reads " << reads << " added " << additional
              << " votes " << votes << '\n';
}

// Direct API users can ask for several passes before the ordinary UCB
// allocator takes over. This produces a strict extension with local
// quotas, even when the default consumer has already finished its pass.
void reserved_extensions() {
    int charged = 0, censored = 0;
    for (const int minimum : {2, 4, 7}) {
        for (int s = 0; s < 256; ++s) {
            const auto control = execute(s, 96, false, true, false, true, minimum);
            const auto shared = execute(s, 96, true, true, false, true, minimum);
            prefix(control, shared);
            const auto& log = shared.log;
            const int width = shared.width;
            int pending = width * minimum;
            std::array<int, 7> uses{};
            for (const auto& v : log.path) {
                const auto& e = v.attempt;
                if (pending && v.extension && e.reused_steps) {
                    // Still allocated locally. Even a read must advance
                    // the old cursor before any additional question.
                    check(e.limit + e.reused_steps <= 96, "unreserved response");
                    if (96 - e.before <= 3 * pending) {
                        check(e.limit + e.reused_steps <= e.before + 3, "local allowance expanded");
                    }
                    ++charged;
                    censored += v.pending_layer != 0;
                }
                if (e.complete && e.candidate < width && ++uses[e.candidate] <= minimum) --pending;
            }
        }
    }
    check(charged && censored, "missing local reservation");
    std::cout << "reserved " << charged << " incomplete " << censored << '\n';
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--reserved") {
        reserved_extensions();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--multiple") {
        multiple_proposals();
        return 0;
    }
    if (argc == 1) multiple_proposals();
    Summary s;
    if (argc == 2 && std::string_view(argv[1]) == "--keys") {
        std::uint64_t seed;
        while (std::cin >> seed) experiment(seed, 96, s);
        if (!std::cin.eof() || !s.cases) return 2;
    } else {
        if (argc != 1) return 2;
        reserved_extensions();
        for (int p = 0; p < 128; ++p) for (int cap = 64; cap <= 96; ++cap) experiment(p, cap, s);
        check(s.recovered && s.coexisting && s.held && s.reopened && s.at_limit && s.counter && s.follow &&
              s.attempted && s.one, "lost boundary witness");
    }
    std::cout << "cases " << s.cases << " prior " << s.prior << " recovered " << s.recovered
              << " two " << s.coexisting << " held " << s.held << " at_cap " << s.at_limit
              << " old_failed " << s.prior_failed << " resolved " << s.reopened
              << " new_attempts " << s.new_visits << " total_new_votes " << s.accepted
              << " failed " << s.truncated << " counter " << s.counter << " follow " << s.follow
              << " changed " << s.changed << " extra_paid " << s.extra_paid
              << " single " << s.attempted << " valid " << s.one << " single_changes " << s.switched_first << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
