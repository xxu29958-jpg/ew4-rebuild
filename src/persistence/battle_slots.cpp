#include "persistence/battle_slots.hpp"

namespace ew4::persistence {
std::filesystem::path battle_slot_path(const std::filesystem::path &root, int mode, int slot) {
    if ((mode != 1 && mode != 2) || slot < 0 || slot > 6)
        throw SaveError(SaveErrorKind::invalid_state, "无效的战役或征服存档槽");
    return root / (mode == 1 ? "campaign" : "conquest") / std::to_string(slot);
}
LoadedCareer load_battle_slot(const std::filesystem::path &root, int mode, int slot,
                             std::string_view content, std::string_view profile,
                             const rules::CombatDefinitions &definitions) {
    const auto path = battle_slot_path(root, mode, slot);
    if (!std::filesystem::exists(path))
        return {};
    auto result = load_career(path, content, profile, definitions);
    if (result.saved && (!result.saved->state.battle || result.saved->state.battle->battle.game_mode != mode))
        throw SaveError(SaveErrorKind::invalid_state, "存档槽模式不匹配");
    return result;
}
std::uint64_t save_battle_slot(const std::filesystem::path &root, int slot,
                              const runtime::CareerState &career,
                              const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                              const std::optional<BattleViewport> &viewport) {
    if (!career.battle)
        throw SaveError(SaveErrorKind::invalid_state, "当前没有可保存的战斗");
    const auto path = battle_slot_path(root, career.battle->battle.game_mode, slot);
    // Validate before creating a new directory; the existing two-record writer
    // rejects corrupt/future records and stale overwrite tokens under its lock.
    validate_career_state(career, definitions);
    std::filesystem::create_directories(path);
    return save_career(path, career, definitions, expected_generation, {}, viewport);
}
void preserve_suspended_battle(const std::filesystem::path &root, const runtime::CareerState &current,
                               int incoming_mode, const rules::CombatDefinitions &definitions,
                               const std::optional<BattleViewport> &viewport) {
    if (!current.battle || current.battle->battle.game_mode == incoming_mode)
        return;
    const auto previous = load_battle_slot(root, current.battle->battle.game_mode, 0,
                                           current.content_id, current.profile_content_id, definitions);
    if (previous.saved && previous.saved->state == current && previous.saved->viewport == viewport)
        return;
    save_battle_slot(root, 0, current, definitions, previous.saved ? previous.saved->generation : 0, viewport);
}
} // namespace ew4::persistence
