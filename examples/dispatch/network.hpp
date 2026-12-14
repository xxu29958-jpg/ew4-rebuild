#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace dispatch {

inline constexpr int stops = 10;
inline constexpr int road_limit = 5;
using Key = std::uint64_t;
Key checksum(std::string_view bytes);

struct Point { float x, y; };
struct Road { int to, minutes; };
struct Path {
    int distance = -1, parent = -1;
    unsigned trace = 0;
};

struct Network {
    std::string name;
    Key identity{};
    std::array<int, 2> depot{};
    std::array<Point, stops> xy{};
    std::array<std::vector<Road>, stops> roads;
    std::array<std::array<double, stops>, stops> transition{};
    std::array<std::array<Path, stops>, stops> inbound{};
    const Path& path(int from, int to) const { return inbound.at(to).at(from); }
    int minutes(int from, int to) const { return path(from, to).distance; }
    template<class Visit>
    void neighbors(int u, Visit visit) const {
        for (auto r : roads[u]) visit(r.to);
    }
    template<class Visit>
    void expand(int u, Visit visit) const {
        for (auto r : roads[u]) visit(r.to, r.minutes);
    }
    std::vector<Point> route(int from, int to) const;
};

std::vector<Network> read_networks(const std::filesystem::path& path);
std::vector<Network> parse_networks(std::string_view data);

} // namespace dispatch
