#include "journal.hpp"
#include "catalog.hpp"
#include "conditional_table.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <tuple>
#include <memory>
#include <set>
#include <sstream>
#include <span>
#include <stdexcept>

namespace dispatch {
namespace {
namespace fs = std::filesystem;

struct Request {
    const Network* g{};
    Key seed{};
    int first{};
    std::array<Policy, 2> policies;
    Key configuration(const std::string& source = RELAY_SOURCE_SHA256) const {
        return checksum(std::string(rules_id) + "/" + source + "/" + std::string(model_sha256) + "/" +
                        profile(policies[0]) + "/" + profile(policies[1]) + "/" + std::to_string(limit));
    }
};

Request read(const std::vector<Network>& networks, const std::string& line) {
    Request r;
    std::istringstream in(line);
    std::string network, left, right, extra, seed;
    if (!(in >> network >> seed >> r.first >> left >> right) || (in >> extra))
        throw std::invalid_argument("expected network seed initiative left_profile right_profile");
    r.seed = std::stoull(seed);
    if (std::to_string(r.seed) != seed || (r.first != 0 && r.first != 1))
        throw std::invalid_argument("invalid seed or initiative");
    r.policies = {parse_profile(left), parse_profile(right)};
    for (auto& g : networks) if (g.name == network) r.g = &g;
    if (!r.g) throw std::invalid_argument("unknown network");
    return r;
}

std::string triplet(const Manifest& m) {
    return std::to_string(m[0]) + "," + std::to_string(m[1]) + "," + std::to_string(m[2]);
}

template<class... Fields>
void row(std::ostream& out, const Fields&... fields) {
    int n = 0;
    ((out << (n++ ? "\t" : "") << fields), ...);
    out << '\n';
}

std::ofstream create(const fs::path& file) {
    if (fs::exists(file)) throw std::runtime_error("output already exists");
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(file, std::ios::binary);
    return out;
}

void write(const fs::path& file, std::string_view content) {
    auto out = create(file);
    out << content;
    out.close();
}

template<class Stream>
struct Tables {
    Stream actions, roots, charges, groups, jobs, trips, shapes;
    void columns() {
        row(actions, "turn", "day", "side", "before", "view", "mode", "loads", "winner", "bill",
            "screen", "contender", "final", "nodes", "preparations", "reuses", "predictions", "genomes",
            "reviews", "refills", "extra_offered", "extra_won", "depth", "finalists", "draws", "replies", "cash0_before",
            "cash1_before", "cash0_after", "cash1_after", "received", "after", "traffic", "demand", "arrivals");
        row(roots, "turn", "offer", "loads", "feasible", "extra", "cost", "forecast", "base", "expected", "tail",
            "total", "nodes", "visits", "effective", "stage", "depth", "reply_count", "reply", "counter", "draw", "won");
        row(charges, "turn", "step", "phase", "offer", "draw", "before", "after", "limit", "cached", "value", "complete");
        row(groups, "turn", "phase", "draw", "size", "complete");
        row(jobs, "turn", "id", "destination", "load", "due", "fare", "local_jam_permille");
        row(trips, "turn", "side", "van", "day", "from", "to", "job", "start", "due", "fare", "cost", "outcome", "revenue");
        row(shapes, "turn", "side", "van", "job", "index", "x", "y");
    }
    void append(const Network& g, const View& v, const Decision& d, const Step& step, const Market& b,
                std::span<const Receipt> delivered) {
        const auto& a = v.market;
        const auto& w = d.winner();
        row(actions, d.turn, a.day, d.side, step.before, v.key, d.adjudication_mode, triplet(w.loads), w.id, w.bill,
            d.screen_nodes_spent, d.contender_nodes_spent, d.final_nodes_spent, d.nodes_evaluated,
            d.cost.preparations, d.cost.reuses, d.cost.predictions, d.cost.genomes, d.cost.reviews, d.cost.refills,
            d.cost.group_offers, w.extra, d.max_search_depth, d.adjudication_finalists,
            d.adjudication_panel_draws, w.opponent_reply_coverage,
            a.firms[0].cash, a.firms[1].cash, b.firms[0].cash, b.firms[1].cash,
            delivered.size(), step.after, step.traffic, step.demand, step.arrivals);
        for (auto& j : a.jobs)
            row(jobs, d.turn, j.id, j.to, j.load, j.due, j.fare, v.belief.weight[j.to]);
        for (int k = 0; k < fleet; ++k) if (w.loads[k] >= 0) {
            const auto& j = a.jobs[w.loads[k] % batch];
            int number = 0;
            for (auto pt : g.route(a.firms[d.side].vans[k].at, j.to))
                row(shapes, d.turn, d.side, k, j.id, number++, pt.x, pt.y);
        }
        for (const auto& c : d.candidates) {
            row(roots, d.turn, c.id, triplet(c.loads), c.feasible, c.extra, c.bill, c.forecast, c.base_score,
                c.expected_belief_score, c.worst_belief_score, c.total_score, c.nodes_evaluated, c.root_visits,
                c.effective_visits, c.allocator_stage_reached, c.search_horizon, c.opponent_reply_coverage,
                c.reply, c.counter, c.draw, c.id == w.id);
        }
        int pos = 0;
        for (const auto& t : d.trials)
            row(charges, d.turn, pos++, int(t.phase), t.candidate, t.draw, t.before, t.after, t.limit,
                t.reused_depth, t.value, t.complete);
        for (auto p : d.panels) row(groups, d.turn, int(p.phase), p.draw, p.size, p.complete);
        for (const auto& event : delivered) {
            const auto& t = event.trip;
            const auto& j = t.job;
            row(trips, d.turn, event.side, event.van, event.day, t.at, j.to, j.id, t.start, j.due, j.fare,
                t.bill, int(event.result), event.result == Outcome::delivered ? j.fare : 0);
        }
    }
};

struct Audit : Tables<std::ofstream> {
    fs::path dir;
    explicit Audit(const fs::path& folder) : dir(folder) {
        if (!fs::create_directory(dir)) throw std::runtime_error("audit needs a fresh directory");
        actions = create(dir / "actions.tsv");
        roots = create(dir / "roots.tsv");
        charges = create(dir / "charges.tsv");
        groups = create(dir / "panels.tsv");
        jobs = create(dir / "jobs.tsv");
        trips = create(dir / "receipts.tsv");
        shapes = create(dir / "routes.tsv");
        columns();
    }
    void close() {
        for (auto* f : {&actions, &roots, &charges, &groups, &jobs, &trips, &shapes}) f->close();
    }
};

void header() {
    row(std::cout, "rules", "source", "model", "network", "map_key", "seed", "first", "left", "right",
        "config", "initial", "final", "start", "steps", "nodes", "high", "single", "tree", "staged", "depth4",
        "extra", "selected", "receipts", "left_sent", "left_served", "left_late", "left_beaten", "left_cost",
        "left_revenue", "left_profit", "left_cash", "right_sent", "right_served", "right_late", "right_beaten",
        "right_cost", "right_revenue", "right_profit", "right_cash", "traffic", "demand", "day");
}

Match load_journal(const Network& g, const fs::path& path, Key cfg, std::vector<View>* views = nullptr,
                   std::vector<Survey>* surveys = nullptr, std::vector<std::size_t>* receipt_ends = nullptr) {
    if (fs::file_size(path) >= 8192) throw std::runtime_error("oversized journal");
    std::ifstream file(path, std::ios::binary);
    std::ostringstream in;
    in << file.rdbuf();
    if (file.bad()) throw std::runtime_error("journal read error");
    return restore(g, in.str(), cfg, views, surveys, receipt_ends);
}

template<class T>
std::string list_weights(const std::array<T, stops>& x) {
    std::ostringstream out;
    out << std::setprecision(17);
    for (int i = 0; i < stops; ++i) out << (i == 0 ? "" : ",") << x[i];
    return out.str();
}

void write_beliefs(const Network& g, const std::vector<View>& history, const std::vector<Survey>& surveys) {
    std::array<const Belief*, 2> priors{};
    for (std::size_t i = 0; i < history.size(); ++i) {
        const auto& v = history[i];
        const auto& seen = surveys.at(i);
        const int side = v.market.actor();
        const auto fit = trace_traffic(g, seen, v.market.bulletin, priors[side]);
        row(std::cout, v.market.turn, side, v.key, seen.inspected, seen.sighted, v.market.bulletin,
            int(fit.recovered), list_weights(v.belief.weight), list_weights(fit.current), list_weights(fit.previous));
        priors[side] = &v.belief;
    }
    std::cout << '\n';
}

// Replay the original commands. The solver receives a pre-action view only.
void witness(const Request& r, const fs::path& folder, const std::string& source,
             bool regions, bool beliefs, bool decisions, bool values) {
    if (source.size() != 64 || source.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw std::invalid_argument("invalid archived source identity");
    const auto& g = *r.g;
    const auto cfg = r.configuration(source);
    auto m = load_journal(g, folder / "turn5.relay", cfg);
    std::vector<View> history;
    std::vector<Survey> surveys;
    std::vector<std::size_t> receipt_ends;
    const auto full = load_journal(g, folder / "final.relay", cfg,
                                   regions || beliefs || decisions ? &history : nullptr,
                                   beliefs ? &surveys : nullptr, decisions ? &receipt_ends : nullptr);
    if (m.seed != r.seed || m.first != r.first || m.seed != full.seed || m.first != full.first ||
        m.log.size() != 5 || full.log.size() != 2 * days || !full.world.market.finished() ||
        !std::equal(m.log.begin(), m.log.end(), full.log.begin()))
        throw std::runtime_error("wrong journal prefix or incomplete final");
    Tables<std::ostringstream> tables;
    tables.columns();
    std::ostringstream paths;
    if (values) search::write_conditional_header(paths);
    if (decisions) {
        std::size_t first = 0;
        for (std::size_t i = 0; i < full.log.size(); ++i) {
            const auto& v = history.at(i);
            const auto d = decide(g, v, r.policies[v.market.actor()]);
            const auto& step = full.log[i];
            if (d.order() != step.command)
                throw std::runtime_error("different decision at " + std::to_string(i));
            const auto last = receipt_ends.at(i);
            const auto& after = i + 1 == full.log.size() ? full.world.market : history.at(i + 1).market;
            const auto paid = after.firms[d.side].paid - v.market.firms[d.side].paid;
            if (last < first || last > full.delivered.size() || paid != d.winner().bill)
                throw std::runtime_error("different settlement at " + std::to_string(i));
            if (values) search::write_conditional_rows(paths, d, d.turn, d.side, d.observation);
            else tables.append(g, v, d, step, after, std::span(full.delivered).subspan(first, last - first));
            first = last;
        }
        if (first != full.delivered.size()) throw std::logic_error("missing receipts");
    } else {
        const auto& step = full.log.at(m.log.size());
        const auto v = view(g, m.world);
        const auto d = decide(g, v, r.policies[v.market.actor()]);
        const auto before = m.delivered.size();
        if (d.order() != step.command || apply(g, m, d.order()) != Status::accepted || m.log.back() != step)
            throw std::runtime_error("different decision or settlement at checkpoint");
        tables.append(g, v, d, step, m.world.market, std::span(m.delivered).subspan(before));
    }
    if (values) {
        if (!(std::cout << paths.str()).flush()) throw std::runtime_error("cannot write conditional values");
        return;
    }
    row(std::cout, rules_id, RELAY_SOURCE_SHA256, model_sha256, source, g.identity, cfg, r.configuration(),
        fingerprint(g, full.world), full.log.size(), full.delivered.size(),
        full.world.traffic.state, full.world.demand.state, full.world.market.firms[0].cash,
        full.world.market.firms[1].cash);
    for (auto* f : {&tables.actions, &tables.roots, &tables.charges, &tables.groups,
                    &tables.jobs, &tables.trips, &tables.shapes})
        std::cout << f->str() << '\n';
    if (regions) {
        for (const auto& seen : history) {
            Cost work{};
            const auto result = audit_regions(Catalog(g, seen, r.policies[seen.market.actor()], work));
            row(std::cout, seen.market.turn, seen.market.actor(), seen.key, result.legal, result.peak, result.cells);
        }
        std::cout << '\n';
    }
    if (beliefs) write_beliefs(g, history, surveys);
    if (!std::cout) throw std::runtime_error("witness output");
}

void run(const Request& r, const fs::path& folder, const fs::path& resume) {
    const auto& g = *r.g;
    const Key cfg = r.configuration();
    auto m = begin(g, r.seed, r.first);
    const Key first_hash = fingerprint(g, m.world);
    if (!resume.empty()) {
        m = load_journal(g, resume, cfg);
        if (m.seed != r.seed || m.first != r.first || m.world.market.finished())
            throw std::runtime_error("wrong or completed journal");
    }
    const int offset = m.world.market.turn;
    std::unique_ptr<Audit> audit_log;
    if (!folder.empty()) audit_log = std::make_unique<Audit>(folder);
    int nodes = 0, high = 0, single = 0, tree = 0, staged = 0, deep = 0, extra = 0, selected = 0;
    const auto& b = m.world.market;
    while (!b.finished()) {
        const auto visible = view(g, m.world);
        const auto decision = decide(g, visible, r.policies[b.actor()]);
        const auto count = m.delivered.size();
        const auto& w = decision.winner();
        const auto old = b.firms[decision.side].paid;
        if (apply(g, m, decision.order()) != Status::accepted || b.firms[decision.side].paid - old != w.bill)
            throw std::runtime_error("rejected or mispriced commitment");
        nodes += decision.nodes_evaluated;
        high = std::max(high, decision.nodes_evaluated);
        single += decision.adjudication_mode == "single_or_non_ismcts";
        tree += decision.adjudication_mode == "ismcts_ucb";
        staged += decision.adjudication_mode.starts_with("staged_");
        deep += decision.max_search_depth >= 4;
        extra += decision.cost.group_offers;
        selected += w.extra;
        if (audit_log) {
            audit_log->append(g, visible, decision, m.log.back(), b, std::span(m.delivered).subspan(count));
            if (b.turn == 5) write(folder / "turn5.relay", save(g, m, cfg));
        }
    }
    if (audit_log) {
        audit_log->close();
        write(folder / "final.relay", save(g, m, cfg));
    }
    const auto& x = b.firms[0];
    const auto& y = b.firms[1];
    row(std::cout, rules_id, RELAY_SOURCE_SHA256, model_sha256, g.name, g.identity, r.seed, r.first,
        profile(r.policies[0]), profile(r.policies[1]), cfg, first_hash, fingerprint(g, m.world),
        offset, b.turn - offset, nodes, high, single, tree, staged, deep, extra, selected, m.delivered.size(),
        x.sent, x.served, x.late, x.beaten, x.paid, x.revenue, x.profit(), x.cash,
        y.sent, y.served, y.late, y.beaten, y.paid, y.revenue, y.profit(), y.cash,
        m.world.traffic.state, m.world.demand.state, b.day);
}

} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    using namespace dispatch;
    if (argc < 3 || argc > 5) throw std::invalid_argument(
        "relay batch networks.txt | relay audit networks.txt new_folder [checkpoint] | "
        "relay values|witness|decisions[+regions][+beliefs]|regions|beliefs|regions+beliefs networks.txt archive source_hash");
    const bool audit_mode = std::string_view(argv[1]) == "audit";
    std::string_view request_mode = argv[1];
    constexpr std::string_view prefix = "decisions+";
    const bool values = request_mode == "values";
    const bool decisions = values || request_mode == "decisions" || request_mode.starts_with(prefix);
    if (request_mode.starts_with(prefix)) request_mode.remove_prefix(prefix.size());
    const bool regions = request_mode == "regions" || request_mode == "regions+beliefs";
    const bool beliefs = request_mode == "beliefs" || request_mode == "regions+beliefs";
    const bool read_only = values || regions || beliefs || (!decisions && request_mode == "witness") ||
                           std::string_view(argv[1]) == "decisions";
    if (read_only ? argc != 5 : audit_mode ? argc < 4 : (argc != 3 || std::string_view(argv[1]) != "batch"))
        throw std::invalid_argument("bad command");
    auto networks = read_networks(argv[2]);
    std::string line;
    if (read_only) {
        if (!std::getline(std::cin, line) || std::cin.peek() != std::char_traits<char>::eof())
            throw std::invalid_argument("expected exactly one archived request");
        witness(read(networks, line), argv[3], argv[4], regions, beliefs, decisions, values);
        return 0;
    }
    std::set<std::tuple<Key, Key, int, Key>> ids;
    header();
    while (std::getline(std::cin, line)) {
        const auto request = read(networks, line);
        if (audit_mode && !ids.empty()) throw std::invalid_argument("one request per audit");
        if (!ids.emplace(request.g->identity, request.seed, request.first, request.configuration()).second)
            throw std::invalid_argument("duplicate match");
        run(request, audit_mode ? argv[3] : "", argc == 5 ? argv[4] : "");
    }
    if (ids.empty() || std::cin.bad() || !std::cout) throw std::runtime_error("match I/O failed");
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
