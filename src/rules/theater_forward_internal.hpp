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

void sync_sector_totals_from_subfronts(AbstractSectorState& st) noexcept;
void update_subfront_bayesian(SimSubFront& ssf, int subfront_count, int secondary_enemy_pressure,
                              int march_turns, bool pure_naval_vs_land, bool stalled_same_target,
                              bool apply_attrition) noexcept;
// One traversal of one sampled world. The local response types below
// read only their own sector and immutable decision data. A transfer
// between sectors is never a source. Only a terminal consumer may use
// a composed response: its ordering and value are real, but it has no
// successor world. Effects are never shared across plans or draws.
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
    void complete(const SimulatedReaction& r) {
        if (!cost_) {
            paid_.back().response = r.response;
            paid_.back().actor = r.actor;
        }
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
            const auto pressure = static_cast<std::int64_t>(base) - score;
            if (pressure > std::numeric_limits<int>::max() || !cost_->reuse(cursor, limit)) return std::nullopt;
            auto r = other.response;
            r.estimated_pressure = static_cast<int>(std::max<std::int64_t>(0, pressure));
            return SimulatedReaction{std::move(r), {}, score, other.actor};
        }
        return std::nullopt;
    }
};

int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatDefinitions& defs, int country,
                            const CombatCountrySnapshot& nation, algorithms::OrderedTerms* terms = nullptr);

} // namespace ew4::rules::theater_search
