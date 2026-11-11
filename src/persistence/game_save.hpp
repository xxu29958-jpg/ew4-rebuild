#pragma once

#include "runtime/career_state.hpp"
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
template <class State> struct SavedSnapshot {
    std::uint64_t generation;
    State state;
    std::uint32_t format_version = 0;
};
using SavedGame = SavedSnapshot<runtime::GameState>;
using SavedCareer = SavedSnapshot<runtime::CareerState>;
inline constexpr std::size_t maximum_save_bytes = 64 * 1024 * 1024;
inline constexpr std::uint32_t current_game_format = 6;
inline constexpr std::uint32_t current_career_format = 11;

void validate_game_state(const runtime::GameState &state, const rules::CombatDefinitions &definitions);
// Independent format, not an original-save writer or migration promise.
std::vector<std::byte> encode_game_save(const runtime::GameState &state, std::uint64_t generation,
                                        const rules::CombatDefinitions &definitions);
SavedGame decode_game_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                           const rules::CombatDefinitions &definitions);
void validate_career_state(const runtime::CareerState &state, const rules::CombatDefinitions &definitions);
std::vector<std::byte> encode_career_save(const runtime::CareerState &state, std::uint64_t generation,
                                          const rules::CombatDefinitions &definitions);
SavedCareer decode_career_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                               std::string_view expected_profile_content_id,
                               const rules::CombatDefinitions &definitions);
} // namespace ew4::persistence
