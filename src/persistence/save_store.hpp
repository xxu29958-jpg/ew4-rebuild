#pragma once

#include "persistence/game_save.hpp"
#include <filesystem>
#include <functional>

namespace ew4::persistence {
template <class State> struct LoadedSnapshot {
    std::optional<SavedSnapshot<State>> saved;
    bool recovered_from_corruption = false;
    bool interrupted_write_present = false;
    std::vector<std::string> diagnostics;
    std::filesystem::file_time_type modified{};
};
using LoadedGame = LoadedSnapshot<runtime::GameState>;
using LoadedCareer = LoadedSnapshot<runtime::CareerState>;
enum class SaveStage { pending_written, pending_flushed, committed };
using SaveObserver = std::function<void(SaveStage)>;

// The directory must already exist and be owned by this independent app/slot.
// Fixed independent-format filenames never target an original game save.
// A process-scoped OS lock serializes readers/writers; stale generations fail.
LoadedGame load_game(const std::filesystem::path &directory, std::string_view content_id,
                     const rules::CombatDefinitions &definitions);
std::uint64_t save_game(const std::filesystem::path &directory, const runtime::GameState &state,
                        const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                        const SaveObserver &observer = {},
                        const std::optional<BattleViewport> &viewport = {});
LoadedCareer load_career(const std::filesystem::path &directory, std::string_view content_id,
                         std::string_view profile_content_id, const rules::CombatDefinitions &definitions);
std::uint64_t save_career(const std::filesystem::path &directory, const runtime::CareerState &state,
                          const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                          const SaveObserver &observer = {},
                          const std::optional<BattleViewport> &viewport = {});
} // namespace ew4::persistence
