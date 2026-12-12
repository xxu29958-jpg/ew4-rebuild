#pragma once

#include "rules/ai_execution.hpp"
#include <ostream>

namespace ew4::tools {
inline constexpr auto guarded_entry_header =
    "step\tround\tseat\tphase\tsector\tcity\tsource\tlanding\trole\tvanguard\treserve\tunit\n";

// Observe the real queue and its settlement. A plan or an ordinary move to
// the very same tile cannot witness a guarded entry.
inline void write_guarded_entry(std::ostream& out, int step, const rules::AiTickResult& tick,
                                const rules::AiExecutionState& queue, const rules::CombatSnapshot& position) {
    using namespace rules;
    const bool submitted = tick.status == AiTickStatus::submitted && queue.submitted.has_value();
    const auto* cmd = submitted ? &*queue.submitted : tick.action ? &tick.action->command : nullptr;
    if (!cmd || !cmd->entry_guard) return;
    const auto& guard = *cmd->entry_guard;
    const auto& intent = guard.intent;
    const bool moved = !submitted && std::get<MovementResult>(tick.action->action).status == MovementStatus::applied;
    std::uint64_t unit = 0;
    if (submitted || moved) {
        const auto& cell = position.tiles.at(submitted ? cmd->source : cmd->target);
        if (cell.unit && cell.force_country() == cmd->country) unit = cell.unit->identity;
    }
    out << step << '\t' << intent.round << '\t' << cmd->country << '\t'
        << (submitted ? "submitted" : moved ? "applied" : "rejected") << '\t'
        << intent.sector << '\t' << intent.target << '\t' << cmd->source << '\t' << cmd->target << '\t'
        << (guard.kind == SurgeLanding::capture ? "capture" : "screen") << '\t'
        << intent.vanguard << '\t' << intent.reserve << '\t' << unit << '\n';
}
} // namespace ew4::tools
