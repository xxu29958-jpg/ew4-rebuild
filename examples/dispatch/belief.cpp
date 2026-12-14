#include "rules.hpp"

#include "graph.hpp"
#include "mixture.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dispatch {

static math::Marks covered(const Network& g, const Market& b, int side) {
    // Inspect the depot and each idle van's immediate neighborhood.
    math::Marks mask;
    mask.reset(stops);
    std::vector<std::pair<int, int>> scratch;
    std::vector<int> origins{g.depot[side]};
    for (auto& van : b.firms[side].vans) if (!van.busy()) origins.push_back(van.at);
    math::mark_radius(mask, scratch, origins, 1, [&](int u, auto next) { g.neighbors(u, next); });
    return mask;
}

Survey survey(const Network& g, const Market& b, int jam, int side) {
    const auto mask = covered(g, b, side);
    Survey out;
    for (int i = 0; i < stops; ++i)
        if (mask.contains(i)) out.inspected |= 1u << i;
    if (mask.contains(jam)) out.sighted = jam;
    return out;
}

Belief observe(const Network& g, const Market& b, const Belief& prior, int jam, int side) {
    const auto mask = covered(g, b, side);
    if (mask.contains(jam)) {
        Belief exact;
        exact.weight[jam] = 1000;
        return exact;
    }

    auto predicted = math::predict_markov(prior.weight, g.transition, 1000.);
    if (!b.day) predicted.fill(1. / stops);
    math::NegativeEvidence negative;
    for (int i = 0; i < stops; ++i) {
        if (!negative.retain(predicted[i], mask.contains(i))) predicted[i] = 0.;
    }
    // A quantized or sampled prior can have no surviving support. Recover
    // uniformly *only* on unobserved stops, before reading the bulletin.
    std::array<double, stops> log_mass{};
    for (int i = 0; i < stops; ++i) {
        const double p = negative.remaining > 0. ? predicted[i] : double(!mask.contains(i));
        const double likelihood = (i < stops / 2) == bool(b.bulletin) ? .8 : .2;
        math::mixture::LogMass posterior(p);
        posterior.categorical(1., likelihood);
        log_mass[i] = posterior.value();
    }
    const auto post = math::discrete_posterior(log_mass, std::log2(stops));
    if (!post.valid) throw std::logic_error("impossible observation");
    return {post.permille, post.entropy_milli};
}

int jam_ticket(const Belief& belief, int ticket) {
    // -1 selects the mode. Sampled tickets use the integer lattice.
    if (ticket < -1 || ticket >= 1000) throw std::out_of_range("invalid traffic ticket");
    return int(math::categorical(stops, ticket < 0,
        [&](std::size_t i) { return double(belief.weight[i]) / 1000.; },
        [&] { return (double(ticket) + .5) / 1000.; }));
}

int sample_jam(const Belief& belief, math::SplitMix64& rng, bool modal) {
    return jam_ticket(belief, modal ? -1 : rng.next_int(1000));
}

World sample(const Network& g, const View& v, Key draw, bool modal) {
    World w;
    w.market = v.market;
    const int side = v.market.actor();
    w.beliefs[side] = v.belief;
    w.traffic = {math::mix64(math::combine64(v.key, draw))};
    w.demand = {math::mix64(w.traffic.state ^ 0x6a09e667f3bcc909ULL)};
    w.jam = sample_jam(v.belief, w.traffic, modal);
    // Peer knowledge is reconstructed from public signals and the sampled
    // location, never read from the real opponent.
    Belief flat;
    flat.weight.fill(1000 / stops);
    w.beliefs[1 - side] = observe(g, w.market, flat, w.jam, 1 - side);
    return w;
}

} // namespace dispatch
