#pragma once

#include "continuation.hpp"

#include <algorithm>
#include <cstdint>
#include <ostream>

namespace ew4::search {

// Optional offline table. Neither search nor its adapters depend on streams.
inline void write_conditional_header(std::ostream& out) {
    out << "turn\tseat\tview\tmode\tnodes\twinner\tscreen_leader\tslot\tlegal\tfinalist"
           "\tbasis\tdraws\thorizon\tlevel\tvalue\tcost\tsupport\tties\twitness\n";
}

template<class Report>
void write_conditional_rows(std::ostream& out, const Report& r, int turn, int seat, std::uint64_t view) {
    const auto& pool = r.adjudicated;
    const char* basis = pool.basis == Comparison::shared ? "shared" :
                        pool.basis == Comparison::individual ? "individual" : "none";
    for (std::size_t i = 0; i < r.candidates.size(); ++i) {
        const auto slot = static_cast<int>(i);
        const bool finalist = std::find(pool.slots.begin(), pool.slots.end(), slot) != pool.slots.end();
        const bool legal = r.candidates[i].feasible;
        const auto begin = [&] {
            out << turn << '\t' << seat << '\t' << view << '\t' << r.adjudication_mode << '\t'
                << r.nodes_evaluated << '\t' << r.chosen_candidate_id << '\t' << r.screen_path.reference
                << '\t' << slot << '\t' << int(legal) << '\t' << int(finalist) << '\t' << basis
                << '\t' << r.adjudication_panel_draws << '\t' << r.adjudication_panel_horizon << '\t';
        };
        if (!legal || pool.basis != Comparison::shared) {
            begin();
            out << "-1\t\t\t0\t0\t-1\n";
            continue;
        }
        const auto path = slot == r.screen_path.reference ? r.screen_path : r.conditioned(slot);
        for (std::size_t j = 0; j < path.levels.size(); ++j) {
            begin();
            const auto& v = path.levels[j];
            out << j << '\t';
            if (v.value) out << *v.value;
            out << '\t';
            if (j && v.value) out << path.cost(j).value();
            out << '\t' << v.support << '\t' << v.ties << '\t' << v.witness << '\n';
        }
    }
}

} // namespace ew4::search
