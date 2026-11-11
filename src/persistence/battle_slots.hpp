#pragma once
#include "persistence/save_store.hpp"

namespace ew4::persistence {
// Campaign and conquest each have auto slot 0 and manual slots 1..6.
// The current mode's auto slot is the authoritative career record. Only a
// suspended mode needs a separate auto snapshot when another mode replaces it.
std::filesystem::path battle_slot_path(const std::filesystem::path &root, int mode, int slot);
LoadedCareer load_battle_slot(const std::filesystem::path &root, int mode, int slot,
                             std::string_view content, std::string_view profile,
                             const rules::CombatDefinitions &definitions);
std::uint64_t save_battle_slot(const std::filesystem::path &root, int slot,
                              const runtime::CareerState &career,
                              const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                              const std::optional<BattleViewport> &viewport = {});
void preserve_suspended_battle(const std::filesystem::path &root, const runtime::CareerState &current,
                               int incoming_mode, const rules::CombatDefinitions &definitions,
                               const std::optional<BattleViewport> &viewport = {});
} // namespace ew4::persistence
