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
// Presentation metadata belongs to this exact saved battle, outside its rules
// and random streams. Coordinates are the world-space viewport center; scale
// is relative to the normal artwork size, independent of screen density.
struct BattleViewport {
    float x = 0, y = 0, scale = 1;
    bool operator==(const BattleViewport &) const = default;
};
void validate_viewport(const std::optional<BattleViewport> &viewport);
template <class State> struct SavedSnapshot {
    std::uint64_t generation;
    State state;
    std::uint32_t format_version = 0;
    std::optional<BattleViewport> viewport;
};
using SavedGame = SavedSnapshot<runtime::GameState>;
using SavedCareer = SavedSnapshot<runtime::CareerState>;
inline constexpr std::size_t maximum_save_bytes = 64 * 1024 * 1024;
inline constexpr std::uint32_t current_game_format = 15;
inline constexpr std::uint32_t current_career_format = 20;

void validate_game_state(const runtime::GameState &state, const rules::CombatDefinitions &definitions);
// Independent format, not an original-save writer or migration promise.
std::vector<std::byte> encode_game_save(const runtime::GameState &state, std::uint64_t generation,
                                        const rules::CombatDefinitions &definitions,
                                        const std::optional<BattleViewport> &viewport = {});
SavedGame decode_game_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                           const rules::CombatDefinitions &definitions);
void validate_career_state(const runtime::CareerState &state, const rules::CombatDefinitions &definitions);
std::vector<std::byte> encode_career_save(const runtime::CareerState &state, std::uint64_t generation,
                                          const rules::CombatDefinitions &definitions,
                                          const std::optional<BattleViewport> &viewport = {});
SavedCareer decode_career_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                               std::string_view expected_profile_content_id,
                               const rules::CombatDefinitions &definitions);
} // namespace ew4::persistence
