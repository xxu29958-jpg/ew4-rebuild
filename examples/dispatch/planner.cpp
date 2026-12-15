#include "forward.hpp"

#include "adversary.hpp"
#include "assignment.hpp"
#include "bounded_search.hpp"

#include <algorithm>
#include <map>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace dispatch {

using forward::common_load_prefix;

search::ConditionalPath<3> Decision::conditioned(int slot) const {
    return search::condition<3>(*this, slot, [](const Offer& a, const Offer& b) {
        return common_load_prefix(a.loads, b.loads);
    });
}

bool valid(const Policy& p) {
    return 0 <= p.tail && p.tail <= 80 && 0 <= p.reserve && p.reserve <= 40 &&
           0 <= p.decay && p.decay <= 20 && 0 <= p.contest && p.contest <= 100;
}

std::string profile(const Policy& p) {
    std::ostringstream out;
    out << p.tail << ',' << p.reserve << ',' << p.decay << ',' << p.contest << ',' << p.trained << ',' << p.extra;
    return out.str();
}
Policy parse_profile(std::string_view text) {
    std::istringstream in{std::string(text)};
    Policy p;
    char c{};
    if (!(in >> p.tail >> c >> p.reserve >> c >> p.decay >> c >> p.contest >> c >> p.trained >> c >> p.extra)
        || !valid(p) || profile(p) != text)
        throw std::invalid_argument("invalid policy");
    return p;
}

int encode(const Manifest& loads) {
    int key = 0;
    for (int i : loads) {
        if (i < -1 || i >= days * batch) throw std::invalid_argument("invalid job index");
        key = key * (days * batch + 1) + (i + 1);
    }
    return key;
}

namespace {
template<class Result = Decision>
Result solve(const Network& g, const View& v, const Policy& p, const std::vector<Manifest>* external) {
    if (!consistent(g, v)) throw std::invalid_argument("stale decision view");
    if (!valid(p) || v.market.finished()) throw std::invalid_argument("inactive dispatch");
    Result d;
    d.observation = v.key;
    d.turn = v.market.turn;
    d.side = v.market.actor();
    forward::Model model{g, v, p, d.cost, {}};
    const auto& root = model.prepare(v);
    if (external) {
        if (external->empty() || external->size() > ordinary_width + 1)
            throw std::invalid_argument("external offer count");
        std::map<Manifest, std::size_t> slots;
        for (auto loads : *external) {
            auto o = proposal(root, loads, false);
            d.cost.rejections += !o.feasible;
            search::insert_unique(d.candidates, slots, std::move(o), [](const Offer& item) { return item.loads; });
        }
    } else {
        d.candidates = generate(root, d.cost);
    }
    search::Limits cfg{limit, replies, ordinary_width, 0, 25, 0, false, true, false, false};
    search::schedule_portfolio(cfg, d.candidates, [&](std::size_t, const Offer& o) {
        if (!model.legal(o)) return search::Role::excluded;
        return o.extra ? search::Role::optional : search::Role::ordinary;
    });
    search::run(model, cfg, d.candidates.size(), d);
    if (d.chosen_candidate_id < 0) throw std::invalid_argument("no executable offer");
    reconcile(d);
    return d;
}
} // namespace

Decision decide(const Network& g, const View& v, const Policy& p) { return solve(g, v, p, nullptr); }
AuditedDecision inspect_decision(const Network& g, const View& v, const Policy& p) {
    return solve<AuditedDecision>(g, v, p, nullptr);
}
Decision compare(const Network& g, const View& v, const Policy& p, const std::vector<Manifest>& external) {
    return solve(g, v, p, &external);
}

void reconcile(const Decision& d) {
    const auto fail = [](const char* s) { throw std::logic_error(s); };
    int cursor = 0;
    std::vector<int> total(d.candidates.size());
    for (auto& trial : d.trials) {
        if (trial.before != cursor || trial.after < trial.before || trial.after > trial.limit || trial.limit > limit)
            fail("bad trial ledger");
        total.at(trial.candidate) += trial.after - trial.before;
        cursor = trial.after;
    }
    if (cursor != d.nodes_evaluated || cursor != d.cost.simulated || cursor < 1 || cursor > limit ||
        cursor != d.screen_nodes_spent + d.contender_nodes_spent + d.final_nodes_spent) fail("bad node ledger");
    for (std::size_t i = 0; i < total.size(); ++i) {
        const auto& o = d.candidates[i];
        if (total[i] != o.nodes_evaluated || (total[i] && !o.feasible)) fail("bad offer ledger");
    }
    if (!d.winner().feasible || !d.winner().nodes_evaluated) fail("winner was not evaluated");
    for (auto& p : d.panels) {
        auto full = std::count_if(d.trials.begin(), d.trials.end(), [&](const auto& t) {
            return t.phase == p.phase && t.draw == p.draw && t.complete;
        });
        if ((full == p.size) != p.complete) fail("unreconciled panel");
    }
}
} // namespace dispatch
