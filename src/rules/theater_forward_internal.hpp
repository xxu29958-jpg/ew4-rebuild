#pragma once
#include "rules/theater_forward_model.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>

namespace ew4::rules::theater_search {

inline int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

void sync_sector_totals_from_subfronts(AbstractSectorState& st) noexcept;
void update_subfront_bayesian(SimSubFront& ssf, int subfront_count, int secondary_enemy_pressure,
                              int march_turns, bool pure_naval_vs_land, bool stalled_same_target,
                              bool apply_attrition) noexcept;
int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatDefinitions& defs, int country,
                            const CombatCountrySnapshot& nation);

} // namespace ew4::rules::theater_search
