#pragma once

#include "runtime/game_state.hpp"
#include <cstddef>
#include <span>
#include <stdexcept>

namespace ew4::persistence {
enum class SaveErrorKind { corrupt, incompatible, invalid_state, io, busy, conflict, commit_uncertain };
class SaveError : public std::runtime_error {
  public:
    SaveError(SaveErrorKind kind, const std::string &message) : std::runtime_error(message), kind(kind) {}
    SaveErrorKind kind;
};
struct SavedGame {
    std::uint64_t generation;
    runtime::GameState state;
    std::uint32_t format_version = 0;
};
inline constexpr std::size_t maximum_save_bytes = 64 * 1024 * 1024;

void validate_game_state(const runtime::GameState &state, const rules::CombatDefinitions &definitions);
// Independent format, not an original-save writer or migration promise.
std::vector<std::byte> encode_game_save(const runtime::GameState &state, std::uint64_t generation,
                                        const rules::CombatDefinitions &definitions);
SavedGame decode_game_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                           const rules::CombatDefinitions &definitions);
} // namespace ew4::persistence
