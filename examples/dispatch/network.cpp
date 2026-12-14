#include "network.hpp"

#include "graph.hpp"
#include "motion.hpp"
#include "wavefront.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace dispatch {
namespace math = ew4::algorithms;

// A deterministic identity for local state and trace joins. The release
// manifest additionally uses SHA-256 for each file.
Key checksum(std::string_view bytes) {
    Key value = 14695981039346656037ULL;
    for (unsigned char c : bytes) value = (value ^ c) * 1099511628211ULL;
    return value;
}

namespace {
void check(bool truth) {
    if (!truth) throw std::runtime_error("invalid dispatch network");
}

bool valid(int v) { return v >= 0 && v < stops; }

void prepare(Network& g) {
    std::array<std::vector<Road>, stops> incoming;
    for (int u = 0; u < stops; ++u) {
        auto& roads = g.roads[u];
        std::sort(roads.begin(), roads.end(), [](Road a, Road b) { return a.to < b.to; });
        check(!roads.empty());
        // A traffic jam persists with probability 1/2. Otherwise it follows
        // one outbound road, independently of the dispatchers' actions.
        g.transition[u][u] = .5;
        for (auto [v, cost] : roads) {
            g.transition[u][v] = .5 / static_cast<double>(roads.size());
            incoming[v].push_back({u, cost});
        }
    }
    auto expand = [&](int u, auto add) { g.neighbors(u, add); };
    const auto labels = math::components(stops, [](int) { return true; }, expand, stops);
    check(std::ranges::all_of(labels, [](int i) { return i == 0; }));
    for (int target = 0; target < stops; ++target) {
        auto& table = g.inbound[target];
        table[target].trace = 1U << target;
        check(math::reverse_dial<road_limit>(table, stops, target,
            [&](int v, auto push) {
                for (auto [u, cost] : incoming[v]) {
                    push(u, cost, [u](Path& p, const Path& tail) { p.trace = tail.trace | (1U << u); });
                }
            }, [](int i) { return i; }, [](int, int) {}));
        for (const auto& p : table) check(p.distance >= 0);
    }
}
} // namespace

std::vector<Network> parse_networks(std::string_view data) {
    std::istringstream in{std::string(data)};
    std::string tag;
    std::vector<Network> result;
    std::set<std::string> seen;
    while (in >> tag) {
        check(tag == "network");
        Network g;
        int count{};
        check(bool(in >> g.name >> g.depot[0] >> g.depot[1] >> count));
        check(g.name.size() < 32 && g.name.find_first_not_of("abcdefghijklmnopqrstuvwxyz_") == std::string::npos);
        check(valid(g.depot[0]) && valid(g.depot[1]) && g.depot[0] != g.depot[1]);
        check(count >= stops - 1 && count <= stops * (stops - 1) / 2 && seen.insert(g.name).second);
        std::ostringstream canonical;
        canonical << "roads.v1 " << g.name << ' ' << g.depot[0] << ' ' << g.depot[1];
        for (auto& point : g.xy) {
            int x{}, y{};
            check(bool(in >> x >> y) && 0 <= x && x < 1000 && 0 <= y && y < 1000);
            canonical << ' ' << x << ' ' << y;
            point = {float(x), float(y)};
        }
        std::set<std::pair<int, int>> edges;
        for (int i = 0; i < count; ++i) {
            int a{}, b{}, ab{}, ba{};
            check(bool(in >> a >> b >> ab >> ba) && valid(a) && valid(b) && a != b);
            check(ab > 0 && ab <= road_limit && ba > 0 && ba <= road_limit);
            check(edges.insert(std::minmax(a, b)).second);
            g.roads[a].push_back({b, ab});
            g.roads[b].push_back({a, ba});
            canonical << ' ' << a << ' ' << b << ' ' << ab << ' ' << ba;
        }
        g.identity = checksum(canonical.str());
        prepare(g);
        result.push_back(std::move(g));
    }
    check(!result.empty() && in.eof());
    return result;
}

std::vector<Network> read_networks(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("network file unavailable");
    std::ostringstream buf;
    buf << file.rdbuf();
    return parse_networks(buf.str());
}

// Presentation consumes the computed route. It has no handle to a match.
std::vector<Point> Network::route(int from, int to) const {
    std::vector<Point> points, curve;
    for (int v = from; ; v = path(v, to).parent) {
        points.push_back(xy.at(v));
        if (v == to) break;
        if (points.size() > stops) throw std::logic_error("invalid route");
    }
    math::route_samples(int(points.size()), 8, {.28f, 0, 0, 0, 0, 0, 0, 0},
        [&](int i) { return points[i]; }, [](int) { return math::Corner{true, false, 0}; },
        [](int) { return false; }, [&](Point p, float) { curve.push_back(p); });
    return curve;
}

} // namespace dispatch
