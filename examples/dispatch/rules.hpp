#pragma once

#include "network.hpp"
#include "random.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace dispatch {

namespace math = ew4::algorithms;
inline constexpr std::string_view rules_id = "relay.1";
inline constexpr int fleet = 3, batch = 5, days = 8;
inline constexpr std::array<int, fleet> capacity{1, 2, 3};
inline constexpr int initial_cash = 43, refill = 6, loading_limit = 5;
using Manifest = std::array<int, fleet>; // -1 waits, otherwise a current job ID
inline constexpr Manifest idle{-1, -1, -1};

struct Job {
    int id{}, to{}, load{}, due{}, fare{};
    bool operator==(const Job&) const = default;
};
struct Van {
    int at{}, start = -1;
    Job job{};
    int bill{}, arrival = -1; // 0 committed today, >0 en route
    bool first{};
    bool busy() const { return start >= 0; }
    bool operator==(const Van&) const = default;
};
struct Firm {
    std::array<Van, fleet> vans{};
    int cash = initial_cash, paid{}, revenue{}, sent{}, served{}, late{}, beaten{};
    int profit() const { return revenue - paid; }
    bool operator==(const Firm&) const = default;
};

struct Market {
    int day{}, turn{}, initiative{}, bulletin{};
    std::array<Firm, 2> firms{};
    std::array<Job, batch> jobs{};
    int actor() const { return initiative ^ (turn & 1); }
    bool finished() const { return turn == 2 * days; }
    bool operator==(const Market&) const = default;
};
struct Belief {
    std::array<int, stops> weight{}; // permille
    int entropy{};
    bool operator==(const Belief&) const = default;
};

// The planner accepts only the acting side's copy. Neither the true jam
// nor the other side's observations nor any live PRNG are reachable.
struct View {
    Market market;
    Belief belief;
    Key key;
};
struct World {
    Market market;
    std::array<Belief, 2> beliefs;
    int jam{};
    math::SplitMix64 traffic, demand;
};
struct Command {
    Key view;
    int turn, side;
    Manifest loads;
    bool operator==(const Command&) const = default;
};
enum class Status { accepted, over, authority, stale, unavailable, unknown, duplicate, heavy, deadline, capacity, cash };
std::string_view describe(Status status);

enum class Outcome { delivered, late, beaten };
struct Receipt {
    int side, van, day;
    Van trip;
    Outcome result;
    bool operator==(const Receipt&) const = default;
};
struct Invoice {
    Status status = Status::accepted;
    int cost{}, count{};
    std::array<int, fleet> bills{};
};

// Public information at a day boundary. A negative position records a
// missed sighting, never the hidden stop. Bulletin is already public.
struct Survey {
    unsigned inspected{};
    int sighted = -1;
    bool contains(int i) const { return (inspected & (1u << i)) != 0; }
    bool operator==(const Survey&) const = default;
};
struct TrafficEstimate {
    std::array<double, stops> current{}, previous{};
    double unseen = 0;
    bool recovered = false;
};
Survey survey(const Network& g, const Market& b, int jam, int side);
TrafficEstimate trace_traffic(const Network& g, const Survey& seen, int bulletin, const Belief* previous);

World start(const Network& g, Key seed, int first);
Belief observe(const Network& g, const Market& b, const Belief& prior, int jam, int side);
View view(const Network& g, const World& s);
bool consistent(const Network& g, const View& v);
Key fingerprint(const Network& g, const World& s);
World sample(const Network& g, const View& v, Key draw, bool modal);
int shifts(int minutes);
int price(const Network& g, int from, Job job);
Invoice quote(const Network& g, const Market& b, const Manifest& loads);
Status submit(const Network& g, World& s, const Command& order, std::vector<Receipt>* arrivals = nullptr);
std::string audit(const Market& b);
int sample_jam(const Belief& belief, math::SplitMix64& rng, bool modal);
int jam_ticket(const Belief& belief, int ticket);
int arrival_day(const Path& path, int day, int load, int site, int curb, int dock);
Outcome settlement(int arrival, int due, bool first);

} // namespace dispatch
