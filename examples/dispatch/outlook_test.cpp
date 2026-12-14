// Offline day-three feature extractor, compiled again with the exported fit.
// No world, observation stream, future receipts or seed enters this program.
#include "forecast.hpp"

#include <array>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef RELAY_OUTLOOK_FIT
#include "outlook_fit.hpp"
#endif

namespace {
constexpr std::string_view schema = "relay.1.day3";
constexpr std::array<std::string_view, 7> fields{
    "log_ratio", "log_scale", "diversity", "other_diversity", "frequency", "other_frequency", "overlap"};
#ifdef RELAY_OUTLOOK_FIT
static_assert(outlook_fit::schema == schema && outlook_fit::features == fields);
static_assert(outlook_fit::predictor.lead.fitted && outlook_fit::predictor.service.fitted);
#endif

struct Load {
    std::array<double, 3> by_van{};
    int trips = 0;
    double total() const { return by_van[0] + by_van[1] + by_van[2]; }
};

Load read(std::istringstream& in) {
    Load fleet;
    int lo = 0, hi = 0;
    for (int capacity = 1; capacity <= 3; ++capacity) {
        int mass;
        if (!(in >> mass) || mass < 0 || mass > 3 * capacity) throw std::invalid_argument("bad load");
        fleet.by_van[capacity - 1] = mass;
        lo += (mass + capacity - 1) / capacity;
        hi += std::min(3, mass);
    }
    if (!(in >> fleet.trips) || fleet.trips < lo || fleet.trips > hi || fleet.total() > 15)
        throw std::invalid_argument("bad count");
    return fleet;
}

std::array<float, fields.size()> features(const Load& a, const Load& b, int overlap) {
    using namespace ew4::algorithms;
    const LogContrast loads{a.total(), b.total(), 1.};
    return {static_cast<float>(loads.log_ratio()), static_cast<float>(loads.log_scale(6.)),
            normalized_entropy(a.by_van, 0.f), normalized_entropy(b.by_van, 0.f),
            normalized_ratio(a.trips, 9.), normalized_ratio(b.trips, 9.),
            normalized_ratio(overlap, std::max(1, a.trips + b.trips - overlap))};
}
} // namespace

int main() try {
    std::cout << std::setprecision(10) << schema;
#ifdef RELAY_OUTLOOK_FIT
    std::cout << ' ' << outlook_fit::training_sha256;
#else
    for (auto key : fields) std::cout << ' ' << key;
#endif
    std::cout << '\n';
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        const Load a = read(in);
        const Load b = read(in);
        int overlap;
        std::string extra;
        if (!(in >> overlap) || overlap < 0 || overlap > std::min(a.trips, b.trips) ||
            a.trips + b.trips - overlap > 15 || in >> extra)
            throw std::invalid_argument("bad overlap or extra input");
        const auto x = features(a, b, overlap);
#ifdef RELAY_OUTLOOK_FIT
        const auto& p = outlook_fit::predictor;
        const auto z = p.design(x);
        const auto l = p.lead.predict(z);
        const auto s = p.service.predict(z);
        std::cout << l.prob << ' ' << l.logit_std << ' ' << l.epistemic_prob_std
                  << ' ' << s.mean << ' ' << s.epistemic_std << ' ' << s.total_std;
#else
        for (float value : x) std::cout << value << ' ';
#endif
        std::cout << '\n';
    }
    if (std::cin.bad() || !std::cout) throw std::runtime_error("stream failure");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
