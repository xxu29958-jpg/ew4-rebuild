#pragma once

#include "rules/ai_candidate.hpp"
#include <array>
#include <string_view>

namespace ew4::runtime {
// Each client owns one set per execution mode. A first occurrence records
// use, never a count or a relationship between different orders.
class OperatorReceiptEvents {
    std::array<unsigned, 256> seen_{};

public:
    bool first(int seat, std::string_view event) noexcept {
        if (!rules::CandidateDecision::active(seat) || static_cast<unsigned>(seat) >= seen_.size()) return false;
        constexpr std::array<std::string_view, 16> names{
            "u_considered", "g_field", "u_forecast", "u_seed_selected", "u_entry_without_sequence",
            "u_verified", "u_entry_queued", "u_entry_arrived", "u_entry_rejected", "u_entry_mismatch",
            "u_cancel_defender_survived", "u_cancel_independent_clear", "u_cancel_prep_cleared",
            "u_cancel_prep_invalidated", "u_cancel_vanguard_lost", "u_cancel_entry_closed"};
        unsigned bit = 1;
        for (auto name : names) {
            if (name == event) {
                if (seen_[seat] & bit) return false;
                seen_[seat] |= bit;
                return true;
            }
            bit <<= 1;
        }
        return false;
    }
};
} // namespace ew4::runtime
