#include "journal.hpp"

#include <sstream>
#include <stdexcept>

namespace dispatch {

namespace {
Key receipts(const std::vector<Receipt>& items, std::size_t first) {
    Key h = 0;
    for (std::size_t i = first; i < items.size(); ++i) {
        const auto& r = items[i];
        const auto& v = r.trip;
        for (int x : {r.side, r.van, r.day, int(r.result), v.at, v.start, v.bill, v.arrival,
                      v.job.id, v.job.to, v.job.load, v.job.fare, v.job.due, int(v.first)})
            h = math::combine64(h, static_cast<Key>(x));
    }
    return h;
}

void require(bool ok) {
    if (!ok) throw std::runtime_error("invalid dispatch journal");
}
} // namespace

Match begin(const Network& g, Key seed, int first) {
    return {seed, first, start(g, seed, first), {}, {}};
}

Status apply(const Network& g, Match& match, const Command& command) {
    auto& w = match.world;
    const auto before = fingerprint(g, w);
    const auto first = match.delivered.size();
    const auto status = submit(g, w, command, &match.delivered);
    if (status != Status::accepted) return status;
    require(audit(w.market).empty());
    match.log.push_back({command, before, fingerprint(g, w), w.traffic.state, w.demand.state,
                         receipts(match.delivered, first)});
    return status;
}

std::string save(const Network& g, const Match& match, Key configuration) {
    std::ostringstream out;
    out << rules_id << ' ' << g.identity << ' ' << configuration << ' ' << match.seed << ' '
        << match.first << ' ' << match.log.size() << '\n';
    for (auto& step : match.log) {
        const auto& c = step.command;
        out << c.turn << ' ' << c.side << ' ' << c.view;
        for (int job : c.loads) out << ' ' << job;
        out << ' ' << step.before << ' ' << step.after << ' ' << step.traffic << ' '
            << step.demand << ' ' << step.arrivals << '\n';
    }
    out << "end " << fingerprint(g, match.world) << '\n';
    const auto body = out.str();
    return body + std::to_string(checksum(body)) + "\n";
}

Match restore(const Network& g, std::string_view data, Key configuration,
              std::vector<View>* observations, std::vector<Survey>* surveys,
              std::vector<std::size_t>* receipt_ends) {
    std::vector<std::size_t> ends;
    std::vector<Survey> readings;
    std::vector<View> history;
    require(!data.empty() && data.size() < 8192);
    std::istringstream in{std::string(data)};
    std::string name;
    Key map{}, cfg{}, seed{};
    int first{}, count{};
    require(bool(in >> name >> map >> cfg >> seed >> first >> count));
    require(name == rules_id && map == g.identity && cfg == configuration && count >= 0 && count <= 2 * days);
    auto m = begin(g, seed, first);
    for (int i = 0; i < count; ++i) {
        Step recorded{};
        auto& c = recorded.command;
        require(bool(in >> c.turn >> c.side >> c.view));
        for (int& job : c.loads) require(bool(in >> job));
        require(bool(in >> recorded.before >> recorded.after >> recorded.traffic >> recorded.demand >> recorded.arrivals));
        if (observations) history.push_back(view(g, m.world));
        if (surveys) {
            const auto& w = m.world;
            readings.push_back(survey(g, w.market, w.jam, w.market.actor()));
        }
        require(apply(g, m, c) == Status::accepted && recorded == m.log.back());
        if (receipt_ends) ends.push_back(m.delivered.size());
    }
    // Exact canonical text rejects extra records, stale checksums, ignored
    // suffixes, alternate signs and truncation, even with a valid prefix.
    require(save(g, m, configuration) == data);
    if (observations) observations->swap(history);
    if (surveys) surveys->swap(readings);
    if (receipt_ends) receipt_ends->swap(ends);
    return m;
}

} // namespace dispatch
