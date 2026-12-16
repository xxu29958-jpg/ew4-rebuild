#pragma once
#include "rules/theater_forward_model.hpp"
#include "algorithms/ordered_terms.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>
#include <cstdint>
#include <limits>

namespace ew4::rules::theater_search {

inline int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

// A missing ID in an explicit partition (e.g. a third isolated landmass)
// must not be charged to an unrelated line. Synthetic worlds may omit the roster.
inline int reserve_source_front(const CombatSnapshot& board, const AbstractTheaterWorld& world,
                                const AbstractSectorState& sector, std::uint64_t id, int tile) {
    if (!sector.own_fronts) return resolve_subfront_for_tile(board, world, sector, tile);
    for (int i = 0; i < std::clamp(sector.subfront_count, 1, 2); ++i) {
        const auto& units = (*sector.own_fronts)[static_cast<std::size_t>(i)];
        if (std::any_of(units.begin(), units.end(), [id](const auto& u) { return u.first == id; })) return i;
    }
    return -1;
}

// A land objective with no active sea neighbor. Terrain only.
inline bool inland_target(const CombatSnapshot& board, int target) {
    if (target < 0 || target >= board.grid.tile_count() || board.tiles[target].terrain_id == 1) return false;
    for (int nb : board.grid.neighbors(target)) {
        if (nb >= 0 && board.tiles[nb].active && board.tiles[nb].terrain_id == 1) return false;
    }
    return true;
}

// The two opening predictions share the state *before either* takes losses.
// A later response instead sees the then-current strength on the other line.
inline int opening_peer_pressure(const AbstractSectorState& sector, int index, bool simultaneous) noexcept {
    if (sector.subfront_count != 2) return 0;
    const auto& peer = sector.sim_subfronts[static_cast<std::size_t>(1 - index)];
    return simultaneous ? peer.initial_enemy_strength : peer.state.enemy_strength;
}

void sync_sector_totals_from_subfronts(AbstractSectorState& st) noexcept;
void refresh_sector_bayes(AbstractSectorState& sector, int index) noexcept;
void shift_landing_force(const CombatSnapshot& board, AbstractSectorState& sector, int delta);
void update_subfront_bayesian(SimSubFront& ssf, int subfront_count, int secondary_enemy_pressure,
                              int march_turns, bool pure_naval_vs_land, bool stalled_same_target,
                              bool apply_attrition) noexcept;

// One comparison, one immutable view and one shared draw. The table
// borrows post-plan inputs from this draw's stable cache entries. It owns
// only the changed sector and raw score block for each paid response.
// Cross-sector transfers and score-only leaves never enter this table.
class SharedReactions {
    struct Paid {
        const AbstractSectorState* input;
        AbstractSectorState output;
        int advance;
        OpponentResponse response;
        ReachableActor actor;
    };
    algorithms::LocalTransitions<Paid> paid_;
    const ResponseFailures& view_;
    int horizon_;
    search::ReuseCost* reservation_;
    int recovered_ = 0;

    static bool same(const AbstractSectorState& a, const AbstractSectorState& b) {
        if (a != b) return false;
        // Equality of finite floating values leaves signed zeros ambiguous.
        const auto exact = [](float x, float y) {
            return std::isfinite(x) && std::signbit(x) == std::signbit(y);
        };
        for (std::size_t i = 0; i < a.sim_subfronts.size(); ++i) {
            const auto& x = a.sim_subfronts[i];
            const auto& y = b.sim_subfronts[i];
            if (!exact(x.p_front_hold, y.p_front_hold) || !exact(x.p_siege_capture, y.p_siege_capture) ||
                !exact(x.predictive_sigma, y.predictive_sigma) || !exact(x.advance_momentum_f, y.advance_momentum_f))
                return false;
        }
        return true;
    }

public:
    SharedReactions(const ResponseFailures& view, int horizon, search::ReuseCost* reservation = nullptr)
        : view_(view), horizon_(horizon), reservation_(reservation) {}
    bool deferred() const { return reservation_ != nullptr; }
    int recovered_steps() const { return recovered_; }
    bool applies(const ResponseFailures* view, int horizon) const {
        return view == &view_ && horizon == horizon_;
    }
    algorithms::OrderedTerms* prepare(bool more) { return paid_.begin(more); }
    void finish(bool complete) { paid_.finish(complete); }

    void save(const AbstractTheaterWorld& before, const SimulatedReaction& r,
              const algorithms::OrderedTerms& terms) {
        const int sector = r.response.target_sector;
        const auto* input = before.find(sector);
        const auto* output = r.world.find(sector);
        if (!input || !output) return;
        paid_.remember(sector, terms, [&] {
            return Paid{input, *output, before.player_advance_pressure, r.response, r.actor};
        });
    }

    std::optional<SimulatedReaction> recover(const AbstractTheaterWorld& before,
            int sector, std::string_view kind, int base, algorithms::OrderedTerms& rebuilt,
            int& cursor, int limit) {
        if (reservation_ && !reservation_->can_read(cursor, limit)) return std::nullopt;
        const auto* input = before.find(sector);
        if (!input) return std::nullopt;
        const auto read = paid_.recover(sector, [&](const Paid& entry) {
            return entry.response.kind == kind && entry.advance == before.player_advance_pressure &&
                   same(*input, *entry.input);
        }, rebuilt);
        if (!read || read->value < std::numeric_limits<int>::min() ||
            read->value > std::numeric_limits<int>::max()) return std::nullopt;
        if (reservation_ && !reservation_->reuse(cursor, limit)) return std::nullopt;
        const auto score = static_cast<int>(std::lround(read->value));
        const auto& entry = read->effect;
        auto response = entry.response;
        response.estimated_pressure = search::score_drop(base, score);
        auto world = before;
        *world.find(sector) = entry.output;
        ++recovered_;
        return SimulatedReaction{std::move(response), std::move(world), score, entry.actor};
    }
};

// One traversal of one sampled world. Disjoint terminal substitutes
// carry only ordering and value. The next path cannot advance them.
class LocalReplies {
    struct Paid {
        OpponentResponse response;
        ReachableActor actor;
        algorithms::OrderedTerms terms;
    };
    std::vector<Paid> paid_;
    const AbstractTheaterWorld* source_ = nullptr;
    search::TerminalCost* cost_ = nullptr;
    std::size_t selected_ = 0;

public:
    bool begin(const AbstractTheaterWorld& world) {
        paid_.clear();
        cost_ = nullptr;
        source_ = nullptr;
        if (!algorithms::OrderedTerms::ordered) return false;
        if (!world.sampled || world.legacy_eval || !world.use_bayesian_eval || world.sectors.size() < 2) return false;
        source_ = &world;
        return true;
    }
    algorithms::OrderedTerms* record() {
        return cost_ ? nullptr : &paid_.emplace_back().terms;
    }
    void complete(const SimulatedReaction& r, SharedReactions* shared) {
        if (!cost_) {
            paid_.back().response = r.response;
            paid_.back().actor = r.actor;
            if (shared) shared->save(*source_, r, paid_.back().terms);
        }
    }
    std::optional<SimulatedReaction> recover(SharedReactions& shared, int sector, std::string_view kind,
                                             int base, int& cursor, int limit) {
        if (cost_ || !source_) return std::nullopt;
        algorithms::OrderedTerms tape;
        auto r = shared.recover(*source_, sector, kind, base, tape, cursor, limit);
        if (r) paid_.push_back({r->response, r->actor, std::move(tape)});
        return r;
    }
    bool select(const AbstractTheaterWorld& source, const SimulatedReaction& first,
                const CounteractionOutcome& counter, search::TerminalCost& cost) {
        if (cost_ || &source != source_ || !counter.kept_world ||
            counter.post_counter_eval != first.post_reaction_eval) return false;
        for (std::size_t i = 0; i < paid_.size(); ++i) {
            if (paid_[i].response != first.response) continue;
            selected_ = i;
            cost_ = &cost;
            return true;
        }
        return false;
    }
    std::optional<SimulatedReaction> leaf(int sector, std::string_view kind, int base, int& cursor, int limit) const {
        if (!cost_ || !cost_->can_read(cursor, limit)) return std::nullopt;
        const auto& selected = paid_[selected_];
        if (selected.response.target_sector == sector) return std::nullopt;
        for (const auto& other : paid_) {
            if (other.response.target_sector != sector || other.response.kind != kind) continue;
            const auto value = selected.terms.substitute(sector, other.terms);
            if (!value || *value < std::numeric_limits<int>::min() ||
                *value > std::numeric_limits<int>::max()) return std::nullopt;
            const int score = static_cast<int>(std::lround(*value));
            if (!cost_->reuse(cursor, limit)) return std::nullopt;
            auto r = other.response;
            r.estimated_pressure = search::score_drop(base, score);
            return SimulatedReaction{std::move(r), {}, score, other.actor};
        }
        return std::nullopt;
    }
};

int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatDefinitions& defs, int country,
                            const CombatCountrySnapshot& nation, algorithms::OrderedTerms* terms = nullptr);

} // namespace ew4::rules::theater_search
