#pragma once

#include "persistence/game_save.hpp"
#include <filesystem>
#include <functional>

namespace ew4::persistence {
struct LoadedGame {
    std::optional<SavedGame> saved;
    bool recovered_from_corruption = false;
    bool interrupted_write_present = false;
    std::vector<std::string> diagnostics;
};
enum class SaveStage { pending_written, pending_flushed, committed };
using SaveObserver = std::function<void(SaveStage)>;

// The directory must already exist and be owned by this independent app/slot.
// Fixed independent-format filenames never target an original game save.
// A process-scoped OS lock serializes readers/writers; stale generations fail.
LoadedGame load_game(const std::filesystem::path &directory, std::string_view content_id,
                     const rules::CombatDefinitions &definitions);
std::uint64_t save_game(const std::filesystem::path &directory, const runtime::GameState &state,
                        const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                        const SaveObserver &observer = {});
} // namespace ew4::persistence
